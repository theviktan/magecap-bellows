#include "ForgeScript/VM/Worker.h"

#include "ForgeScript/VM/VM.h"

#include <algorithm>
#include <exception>
#include <utility>

namespace ForgeScript {

	namespace {

		// How deep a message's values may nest, as in to_data.
		constexpr int c_MaxMessageDepth = 256;
		// The mark a 'when planner says ...' handler carries as its EventSource, before the variable's name.
		// No entity name holds it, so other events never reach these handlers.
		constexpr char c_SaysMark = '\x1f';

		void QueueReport(WorkerShared& shared, WorkerReport report)
		{
			std::lock_guard lock(shared.Mutex);
			if (!shared.Stopping.load(std::memory_order_relaxed))
				shared.Outbox.push_back(std::move(report));
		}

		void QueueError(WorkerShared& shared, const std::string& message, const std::string& file, int line, std::vector<std::string> trace = {})
		{
			WorkerReport report;
			report.Kind = WorkerReport::Type::Error;
			report.ErrorMessage = message;
			report.ErrorFile = file;
			report.ErrorLine = line;
			report.ErrorTrace = std::move(trace);
			QueueReport(shared, std::move(report));
		}

	}

	WorkerShared::WorkerShared() = default;

	WorkerShared::~WorkerShared() = default;

	void RunWorkerMessages(const std::shared_ptr<WorkerShared>& shared)
	{
		for (;;)
		{
			WorkerMessage message;
			{
				std::lock_guard lock(shared->Mutex);
				if (shared->Stopping.load(std::memory_order_relaxed) || shared->Inbox.empty())
				{
					shared->Scheduled = false;
					return;
				}
				message = std::move(shared->Inbox.front());
				shared->Inbox.pop_front();
			}
			VM& vm = *shared->Machine;
			try
			{
				std::vector<Value> values;
				values.reserve(message.Values.size());
				for (const PortableValue& value : message.Values)
					values.push_back(vm.FromPortable(value, shared->WorkerModule));
				// The handlers' own mistakes reach the worker VM's error handler, which queues them.
				vm.Emit(shared->WorkerModule, message.Event, values);
			}
			catch (const RuntimeError& error)
			{
				QueueError(*shared, std::string("The message '") + message.Event + "' couldn't be read: " + error.what(), shared->File, 0);
			}
			catch (const std::exception& error)
			{
				QueueError(*shared, std::string("The worker stopped on an internal error: ") + error.what(), shared->File, 0);
				shared->Stopping.store(true);
			}
		}
	}

	void VM::SetWorkerUnavailableNames(std::vector<std::string> names, std::string reason)
	{
		m_WorkerUnavailableNames = std::move(names);
		m_WorkerUnavailableReason = std::move(reason);
	}

	std::string VM::WorkerUnavailableMessage(const std::string& name) const
	{
		if (!m_AsWorker || std::find(m_WorkerUnavailableNames.begin(), m_WorkerUnavailableNames.end(), name) == m_WorkerUnavailableNames.end())
			return {};
		return "'" + name + "' can't be used in a worker" + (m_WorkerUnavailableReason.empty() ? std::string(".") : ": " + m_WorkerUnavailableReason) +
			" Work out what you need here and send it back with reply, then use '" + name + "' in the script that started the worker.";
	}

	Value VM::StartWorker(Module* owner, const std::string& path)
	{
		if (m_AsWorker)
			throw RuntimeError("A worker can't start another worker. Start them all from the main script.");
		std::string name;
		std::string source;
		if (!ResolveModuleSource(path, name, source))
			throw RuntimeError("start worker can't find the script '" + path + "'. Write its path the way 'use' does, like: start worker \"Planner.forge\"");

		auto shared = std::make_shared<WorkerShared>();
		shared->File = name;
		// A worker exists to do long work away from the frame, so the host's limit on running without a
		// wait (which guards the frame) doesn't apply; stop() and the game's end still stop it.
		VMConfig config = m_Config;
		config.InstructionLimit = 0;
		config.CountInstructions = false;
		shared->Machine = std::make_unique<VM>(config);
		VM& machine = *shared->Machine;
		machine.m_AsWorker = shared.get();
		machine.SetDispatchCheck(c_CheckWorkerStop, true);
		machine.m_WorkerUnavailableNames = m_WorkerUnavailableNames;
		machine.m_WorkerUnavailableReason = m_WorkerUnavailableReason;
		machine.m_ModuleLoader = m_ModuleLoader;

		// The file runs here, now, so a mistake in it is an error on the 'start worker' line.
		std::string firstError;
		machine.SetErrorHandler([&firstError](const ScriptError& error)
		{
			if (firstError.empty())
				firstError = error.ToString();
		});
		machine.SetPrintHandler([this](const std::string& text)
		{
			if (m_PrintHandler)
				m_PrintHandler(text);
		});
		Module* module = machine.CreateModule(name);
		const LoadResult loaded = machine.RunInModule(module, source, name);
		if (!loaded.Success)
		{
			const std::string& why = !firstError.empty() ? firstError : loaded.ErrorMessage;
			throw RuntimeError("The worker '" + name + "' couldn't start: " + why);
		}
		shared->WorkerModule = module;

		// From now on the worker's VM may run on another thread, so it only queues what it says.
		WorkerShared* raw = shared.get();
		machine.SetPrintHandler([raw](const std::string& text)
		{
			WorkerReport report;
			report.Kind = WorkerReport::Type::Print;
			report.Message.Event = text;
			QueueReport(*raw, std::move(report));
		});
		machine.SetErrorHandler([raw](const ScriptError& error)
		{
			// A stopped worker's last instruction fails on purpose; that isn't the game's mistake.
			if (raw->Stopping.load(std::memory_order_relaxed))
				return;
			QueueError(*raw, error.Message, error.File, error.Line, error.Trace);
		});

		WorkerObject* worker = Allocate<WorkerObject>(0, shared, owner);
		m_Workers.push_back(worker);
		return Value::FromObject(worker);
	}

	void VM::Tell(WorkerObject* worker, const std::string& event, const std::vector<Value>& values)
	{
		if (worker->Shared->Stopping.load(std::memory_order_relaxed))
			throw RuntimeError("This worker was stopped, so it can't be told anything. Start a new one with start worker.");
		WorkerMessage message;
		message.Event = event;
		message.Values.reserve(values.size());
		for (const Value& value : values)
			message.Values.push_back(ToPortable(value, "tell"));

		const std::shared_ptr<WorkerShared>& shared = worker->Shared;
		bool schedule = false;
		{
			std::lock_guard lock(shared->Mutex);
			shared->Inbox.push_back(std::move(message));
			if (m_WorkerHost && !shared->Scheduled)
			{
				shared->Scheduled = true;
				schedule = true;
			}
		}
		if (schedule)
		{
			std::shared_ptr<WorkerShared> held = shared;
			m_WorkerHost->Run([held] { RunWorkerMessages(held); });
		}
	}

	void VM::Reply(const std::string& event, const std::vector<Value>& values)
	{
		if (!m_AsWorker)
			throw RuntimeError("'reply' only works in a worker's script, to answer the script that started it. To send an event here, use trigger.");
		WorkerReport report;
		report.Kind = WorkerReport::Type::Reply;
		report.Message.Event = event;
		report.Message.Values.reserve(values.size());
		for (const Value& value : values)
			report.Message.Values.push_back(ToPortable(value, "reply"));
		QueueReport(*m_AsWorker, std::move(report));
	}

	bool VM::CheckWorkerScript(const std::string& path, const std::vector<std::string>* more, std::string& outProblem)
	{
		std::string name;
		std::string source;
		if (!ResolveModuleSource(path, name, source))
		{
			outProblem = "start worker can't find the script '" + path + "'. Write its path the way 'use' does, like: start worker \"Planner.forge\"";
			return false;
		}
		std::vector<std::string> unavailable = m_WorkerUnavailableNames;
		if (more)
			unavailable.insert(unavailable.end(), more->begin(), more->end());
		GCPause pause(*this);
		Module* scratch = Allocate<Module>(0, name);
		CompileOptions options;
		options.ReportMissingScripts = true;
		options.Worker = true;
		options.WorkerUnavailable = &unavailable;
		CompileError error;
		if (CompileScript(*this, scratch, source, name, options, error))
			return true;
		outProblem = "The worker '" + name + "' has a mistake on line " + std::to_string(error.Line) + ": " + error.Message;
		return false;
	}

	bool VM::HasWorkerWork() const
	{
		for (const WorkerObject* worker : m_Workers)
		{
			WorkerShared& shared = *worker->Shared;
			std::lock_guard lock(shared.Mutex);
			if (shared.Scheduled || !shared.Inbox.empty() || !shared.Outbox.empty())
				return true;
		}
		return false;
	}

	void VM::StopWorker(WorkerObject* worker)
	{
		WorkerShared& shared = *worker->Shared;
		shared.Stopping.store(true);
		{
			std::lock_guard lock(shared.Mutex);
			shared.Inbox.clear();
			shared.Outbox.clear();
		}
		m_Workers.erase(std::remove(m_Workers.begin(), m_Workers.end(), worker), m_Workers.end());
	}

	void VM::StopWorkers(Module* module)
	{
		const std::vector<WorkerObject*> workers = m_Workers;
		for (WorkerObject* worker : workers)
		{
			if (!module || worker->Owner == module)
				StopWorker(worker);
		}
	}

	void VM::DeliverWorkerReports()
	{
		if (m_Workers.empty())
			return;
		const std::vector<WorkerObject*> workers = m_Workers;
		for (WorkerObject* worker : workers)
		{
			// A handler for an earlier worker's reply may have stopped this one.
			if (std::find(m_Workers.begin(), m_Workers.end(), worker) == m_Workers.end())
				continue;
			const std::shared_ptr<WorkerShared>& shared = worker->Shared;
			if (!m_WorkerHost)
				RunWorkerMessages(shared);
			std::deque<WorkerReport> reports;
			{
				std::lock_guard lock(shared->Mutex);
				reports.swap(shared->Outbox);
			}
			// Kept reachable while the replies' handlers run, which can drop the last variable holding it.
			Handle held(*this, Value::FromObject(worker));
			for (WorkerReport& report : reports)
			{
				if (shared->Stopping.load(std::memory_order_relaxed))
					break;
				switch (report.Kind)
				{
					case WorkerReport::Type::Print:
						if (m_PrintHandler)
							m_PrintHandler(report.Message.Event);
						break;
					case WorkerReport::Type::Error:
						if (m_ErrorHandler)
						{
							ScriptError error;
							error.Message = report.ErrorMessage;
							error.File = report.ErrorFile;
							error.Line = report.ErrorLine;
							error.Trace = report.ErrorTrace;
							m_ErrorHandler(error);
						}
						break;
					case WorkerReport::Type::Reply:
						DeliverWorkerReply(worker, report.Message);
						break;
				}
			}
		}
	}

	void VM::DeliverWorkerReply(WorkerObject* worker, const WorkerMessage& message)
	{
		Module* owner = worker->Owner;
		if (std::find(m_Modules.begin(), m_Modules.end(), owner) == m_Modules.end())
			return;
		std::vector<Value> values;
		try
		{
			values.reserve(message.Values.size());
			for (const PortableValue& value : message.Values)
				values.push_back(FromPortable(value, owner));
		}
		catch (const RuntimeError& error)
		{
			if (m_ErrorHandler)
			{
				ScriptError failure;
				failure.Message = "The reply '" + message.Event + "' from the worker '" + worker->Shared->File + "' couldn't be read: " + error.what();
				failure.File = owner->Name;
				m_ErrorHandler(failure);
			}
			return;
		}
		// 'when planner says plans ready' carries the mark and the variable's name; it runs when that
		// variable holds this worker as the reply arrives.
		const Value self = Value::FromObject(worker);
		EmitMatching(owner, message.Event, values, [this, owner, &self](const std::string& wanted)
		{
			if (wanted.size() < 2 || wanted[0] != c_SaysMark)
				return false;
			auto global = owner->Globals.find(Intern(std::string_view(wanted).substr(1)));
			return global != owner->Globals.end() && global->second.IsObject() && global->second.AsObject() == self.AsObject();
		});
	}

	std::string VM::SaysSource(const std::string& variable)
	{
		return std::string(1, c_SaysMark) + variable;
	}

	PortableValue VM::ToPortable(const Value& value, const std::string& what)
	{
		std::vector<const Object*> open;
		auto cannot = [&what](const std::string& message) { return RuntimeError("'" + what + "' can't send " + message); };
		std::function<PortableValue(const Value&, int)> take = [&](const Value& v, int depth) -> PortableValue
		{
			PortableValue out;
			if (v.IsNothing())
				return out;
			if (v.IsBool())
			{
				out.Kind = PortableValue::Type::Bool;
				out.Bool = v.AsBool();
				return out;
			}
			if (v.IsNumber())
			{
				out.Kind = PortableValue::Type::Number;
				out.X = v.AsNumber();
				return out;
			}
			const Object* object = v.AsObject();
			const ObjectType type = object->GetType();
			if (type == ObjectType::String)
			{
				out.Kind = PortableValue::Type::Text;
				out.Text = As<String>(v)->Text;
				return out;
			}
			if (type == ObjectType::Vector)
			{
				const Vector* vector = As<Vector>(v);
				out.Kind = PortableValue::Type::Vector;
				out.X = vector->X;
				out.Y = vector->Y;
				out.Z = vector->Z;
				return out;
			}
			const bool container = type == ObjectType::List || type == ObjectType::Map || type == ObjectType::Instance || type == ObjectType::Grid ||
				type == ObjectType::Queue || type == ObjectType::PriorityQueue || type == ObjectType::ValueSet;
			if (!container)
			{
				const std::string hint = type == ObjectType::NativeObject ? " It belongs to the game: send something that finds it again, like its name." :
					" A message carries only data: numbers, text, vectors, lists, maps and objects made from kinds.";
				throw cannot(WithArticle(TypeOf(v)) + "." + hint);
			}
			if (std::find(open.begin(), open.end(), object) != open.end())
				throw cannot("a value that holds itself, because copying it would never end.");
			if (depth >= c_MaxMessageDepth)
				throw cannot("values nested more than 256 deep.");
			open.push_back(object);
			switch (type)
			{
				case ObjectType::List:
				{
					out.Kind = PortableValue::Type::List;
					const std::vector<Value> items = As<List>(v)->Items;
					for (const Value& item : items)
						out.Items.push_back(take(item, depth + 1));
					break;
				}
				case ObjectType::Map:
				{
					out.Kind = PortableValue::Type::Map;
					const std::vector<Map::Entry> entries = As<Map>(v)->Entries;
					for (const Map::Entry& entry : entries)
					{
						out.Items.push_back(take(entry.Key, depth + 1));
						out.Items.push_back(take(entry.Item, depth + 1));
					}
					break;
				}
				case ObjectType::Instance:
				{
					const Instance* instance = As<Instance>(v);
					out.Kind = PortableValue::Type::Object;
					out.Text = instance->Class->Name->Text;
					const std::vector<String*> fields = instance->FieldOrder;
					for (String* field : fields)
					{
						auto found = instance->Fields.find(field);
						if (found == instance->Fields.end())
							continue;
						out.Names.push_back(field->Text);
						out.Items.push_back(take(found->second, depth + 1));
					}
					break;
				}
				case ObjectType::Grid:
				{
					const Grid* grid = As<Grid>(v);
					out.Kind = PortableValue::Type::Grid;
					out.Numbers = { static_cast<double>(grid->Width), static_cast<double>(grid->Height) };
					const std::vector<Value> cells = grid->Cells;
					for (const Value& cell : cells)
						out.Items.push_back(take(cell, depth + 1));
					break;
				}
				case ObjectType::Queue:
				{
					out.Kind = PortableValue::Type::Queue;
					const std::deque<Value> items = As<Queue>(v)->Items;
					for (const Value& item : items)
						out.Items.push_back(take(item, depth + 1));
					break;
				}
				case ObjectType::PriorityQueue:
				{
					out.Kind = PortableValue::Type::PriorityQueue;
					const std::vector<PriorityQueue::Entry> entries = As<PriorityQueue>(v)->Sorted();
					for (const PriorityQueue::Entry& entry : entries)
					{
						out.Items.push_back(take(entry.Item, depth + 1));
						out.Numbers.push_back(entry.Priority);
					}
					break;
				}
				case ObjectType::ValueSet:
				{
					out.Kind = PortableValue::Type::Set;
					const std::vector<Value> items = As<ValueSet>(v)->Items;
					for (const Value& item : items)
						out.Items.push_back(take(item, depth + 1));
					break;
				}
				default:
					break;
			}
			open.pop_back();
			return out;
		};
		return take(value, 0);
	}

	Value VM::FromPortable(const PortableValue& value, Module* scope)
	{
		// Nothing here runs script code, so the collector can't run until the values are in use.
		switch (value.Kind)
		{
			case PortableValue::Type::Nothing:
				return Value();
			case PortableValue::Type::Bool:
				return Value::FromBool(value.Bool);
			case PortableValue::Type::Number:
				return Value::FromNumber(value.X);
			case PortableValue::Type::Text:
				return MakeText(value.Text);
			case PortableValue::Type::Vector:
				return MakeVector(value.X, value.Y, value.Z);
			case PortableValue::Type::List:
			{
				Value list = MakeList();
				for (const PortableValue& item : value.Items)
					As<List>(list)->Items.push_back(FromPortable(item, scope));
				return list;
			}
			case PortableValue::Type::Map:
			{
				Value map = MakeMap();
				for (size_t i = 0; i + 1 < value.Items.size(); i += 2)
					As<Map>(map)->Set(FromPortable(value.Items[i], scope), FromPortable(value.Items[i + 1], scope));
				return map;
			}
			case PortableValue::Type::Object:
			{
				Kind* kind = FindKindNamed(scope, value.Text);
				if (!kind)
				{
					throw RuntimeError("it carries an object made from the kind '" + value.Text + "', and this script has no kind by that name. "
						"Write the same kind in both scripts, or put it in a script both of them use.");
				}
				Instance* instance = Allocate<Instance>(0, kind);
				Value made = Value::FromObject(instance);
				for (size_t i = 0; i < value.Names.size() && i < value.Items.size(); i++)
					instance->SetField(Intern(value.Names[i]), FromPortable(value.Items[i], scope));
				return made;
			}
			case PortableValue::Type::Grid:
			{
				const int32_t width = value.Numbers.size() == 2 ? static_cast<int32_t>(value.Numbers[0]) : 0;
				const int32_t height = value.Numbers.size() == 2 ? static_cast<int32_t>(value.Numbers[1]) : 0;
				Value grid = MakeGrid(width, height, Value());
				std::vector<Value>& cells = As<Grid>(grid)->Cells;
				for (size_t i = 0; i < cells.size() && i < value.Items.size(); i++)
					cells[i] = FromPortable(value.Items[i], scope);
				return grid;
			}
			case PortableValue::Type::Queue:
			{
				Value queue = MakeQueue();
				for (const PortableValue& item : value.Items)
					As<Queue>(queue)->Items.push_back(FromPortable(item, scope));
				return queue;
			}
			case PortableValue::Type::PriorityQueue:
			{
				Value queue = MakePriorityQueue();
				for (size_t i = 0; i < value.Items.size() && i < value.Numbers.size(); i++)
					As<PriorityQueue>(queue)->Push(value.Numbers[i], FromPortable(value.Items[i], scope));
				return queue;
			}
			case PortableValue::Type::Set:
			{
				Value set = MakeSet();
				for (const PortableValue& item : value.Items)
					As<ValueSet>(set)->AddNew(FromPortable(item, scope));
				return set;
			}
		}
		return Value();
	}

}
