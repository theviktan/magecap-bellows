#include "ForgeScript/Core/Value.h"

#include "ForgeScript/API/Native.h"
#include "ForgeScript/Core/Object.h"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <deque>
#include <functional>
#include <set>
#include <utility>
#include <vector>

namespace ForgeScript {

	bool ComparedByContents(const Object* object)
	{
		return object->GetType() == ObjectType::Vector || object->GetType() == ObjectType::NativeObject;
	}

	bool Value::operator==(const Value& other) const
	{
		if (m_Type != other.m_Type)
			return false;

		switch (m_Type)
		{
			case ValueType::Nothing: return true;
			case ValueType::Boolean: return m_Bool == other.m_Bool;
			case ValueType::Number:  return m_Number == other.m_Number;
			case ValueType::Object:
			{
				if (m_Object == other.m_Object)
					return true;

				// Text is interned, so two equal texts are always the same object.
				// Vectors are compared by their components.
				if (m_Object->GetType() == ObjectType::Vector && other.m_Object->GetType() == ObjectType::Vector)
				{
					const Vector* a = static_cast<const Vector*>(m_Object);
					const Vector* b = static_cast<const Vector*>(other.m_Object);
					return a->X == b->X && a->Y == b->Y && a->Z == b->Z;
				}
				// Two wrappers of the same C++ object are equal when the type says so.
				if (m_Object->GetType() == ObjectType::NativeObject && other.m_Object->GetType() == ObjectType::NativeObject)
				{
					const NativeObject* a = static_cast<const NativeObject*>(m_Object);
					const NativeObject* b = static_cast<const NativeObject*>(other.m_Object);
					return a->Type == b->Type && a->Type->Equals && a->Type->Equals(a->Data, b->Data);
				}
				return false;
			}
		}
		return false;
	}

	bool ContentsEqual(const Value& a, const Value& b)
	{
		// Compare with a work list instead of recursion, so deeply nested data cannot overflow the C++
		// stack. A pair of containers already being compared counts as equal, which ends cycles.
		std::vector<std::pair<Value, Value>> work = { { a, b } };
		std::set<std::pair<const Object*, const Object*>> seen;
		while (!work.empty())
		{
			auto [x, y] = work.back();
			work.pop_back();
			if (x == y)
				continue;

			if (!x.IsObject() || !y.IsObject() || x.AsObject()->GetType() != y.AsObject()->GetType())
				return false;
			const ObjectType type = x.AsObject()->GetType();
			if (type != ObjectType::List && type != ObjectType::Map && type != ObjectType::Grid && type != ObjectType::Queue &&
				type != ObjectType::PriorityQueue && type != ObjectType::ValueSet)
				return false;
			if (!seen.insert({ x.AsObject(), y.AsObject() }).second)
				continue;

			if (type == ObjectType::Grid)
			{
				// Grids are equal when they are the same size and hold equal values in the same spots.
				const Grid* left = static_cast<const Grid*>(x.AsObject());
				const Grid* right = static_cast<const Grid*>(y.AsObject());
				if (left->Width != right->Width || left->Height != right->Height)
					return false;
				for (size_t i = 0; i < left->Cells.size(); i++)
					work.push_back({ left->Cells[i], right->Cells[i] });
			}
			else if (type == ObjectType::Queue)
			{
				const std::deque<Value>& left = static_cast<const Queue*>(x.AsObject())->Items;
				const std::deque<Value>& right = static_cast<const Queue*>(y.AsObject())->Items;
				if (left.size() != right.size())
					return false;
				for (size_t i = 0; i < left.size(); i++)
					work.push_back({ left[i], right[i] });
			}
			else if (type == ObjectType::PriorityQueue)
			{
				// Equal when 'next' would take out equal items with equal priorities, in the same order.
				const std::vector<PriorityQueue::Entry> left = static_cast<const PriorityQueue*>(x.AsObject())->Sorted();
				const std::vector<PriorityQueue::Entry> right = static_cast<const PriorityQueue*>(y.AsObject())->Sorted();
				if (left.size() != right.size())
					return false;
				for (size_t i = 0; i < left.size(); i++)
				{
					if (left[i].Priority != right[i].Priority)
						return false;
					work.push_back({ left[i].Item, right[i].Item });
				}
			}
			else if (type == ObjectType::ValueSet)
			{
				// Sets are equal when they have the same members, in any order.
				const ValueSet* left = static_cast<const ValueSet*>(x.AsObject());
				const ValueSet* right = static_cast<const ValueSet*>(y.AsObject());
				if (left->Items.size() != right->Items.size())
					return false;
				for (const Value& member : left->Items)
				{
					if (right->Find(member) < 0)
						return false;
				}
			}
			else if (type == ObjectType::List)
			{
				const std::vector<Value>& left = static_cast<const List*>(x.AsObject())->Items;
				const std::vector<Value>& right = static_cast<const List*>(y.AsObject())->Items;
				if (left.size() != right.size())
					return false;
				for (size_t i = 0; i < left.size(); i++)
					work.push_back({ left[i], right[i] });
			}
			else
			{
				const Map* left = static_cast<const Map*>(x.AsObject());
				const Map* right = static_cast<const Map*>(y.AsObject());
				if (left->Size() != right->Size())
					return false;
				for (const Map::Entry& entry : left->Entries)
				{
					Value other;
					if (!right->Get(entry.Key, other))
						return false;
					work.push_back({ entry.Item, other });
				}
			}
		}
		return true;
	}

	static size_t HashDouble(double number)
	{
		// Make 0 and -0 hash the same because they compare equal.
		if (number == 0.0)
			number = 0.0;
		return std::hash<double>{}(number);
	}

	size_t ValueHash::operator()(const Value& value) const
	{
		switch (value.GetType())
		{
			case ValueType::Nothing: return 0x9e3779b9u;
			case ValueType::Boolean: return value.AsBool() ? 1231u : 1237u;
			case ValueType::Number:  return HashDouble(value.AsNumber());
			case ValueType::Object:
			{
				Object* object = value.AsObject();
				if (object->GetType() == ObjectType::String)
					return static_cast<String*>(object)->Hash;
				if (object->GetType() == ObjectType::Vector)
				{
					const Vector* v = static_cast<const Vector*>(object);
					size_t hash = HashDouble(v->X);
					hash ^= HashDouble(v->Y) + 0x9e3779b9u + (hash << 6) + (hash >> 2);
					hash ^= HashDouble(v->Z) + 0x9e3779b9u + (hash << 6) + (hash >> 2);
					return hash;
				}
				if (object->GetType() == ObjectType::NativeObject)
				{
					const NativeObject* native = static_cast<const NativeObject*>(object);
					if (native->Type->Equals && native->Type->Hash)
						return native->Type->Hash(native->Data);
				}
				return std::hash<const void*>{}(object);
			}
		}
		return 0;
	}

	static size_t Combine(size_t hash, size_t more)
	{
		return hash ^ (more + 0x9e3779b9u + (hash << 6) + (hash >> 2));
	}

	static size_t ContentHashAt(const Value& value, int depth)
	{
		if (!value.IsObject())
			return ValueHash{}(value);
		const Object* object = value.AsObject();
		switch (object->GetType())
		{
			case ObjectType::List:
			{
				// The length and the first few items, a few levels down: enough to tell spots like [2, 1]
				// apart, and bounded, so a huge or self-containing list hashes quickly.
				const std::vector<Value>& items = static_cast<const List*>(object)->Items;
				size_t hash = Combine(0x51ed27u, items.size());
				if (depth < 3)
				{
					for (size_t i = 0; i < items.size() && i < 16; i++)
						hash = Combine(hash, ContentHashAt(items[i], depth + 1));
				}
				return hash;
			}
			// Equal maps can list their keys in different orders, so only their size is hashed. The
			// other containers can change while a set holds them, so they hash by their type alone;
			// ContentsEqual tells them apart.
			case ObjectType::Map:           return Combine(0x3a9u, static_cast<const Map*>(object)->Size());
			case ObjectType::Grid:          return 0x67726964u;
			case ObjectType::Queue:         return 0x71756575u;
			case ObjectType::PriorityQueue: return 0x70717565u;
			case ObjectType::ValueSet:      return 0x73657473u;
			default:                        return ValueHash{}(value);
		}
	}

	size_t ContentHash(const Value& value)
	{
		return ContentHashAt(value, 0);
	}

	std::string FormatNumber(double number)
	{
		if (std::isnan(number))
			return "not a number";
		if (std::isinf(number))
			return number > 0 ? "infinity" : "-infinity";

		char buffer[64];
		if (number == std::floor(number) && std::fabs(number) < 1e15)
		{
			// Whole numbers are most of what scripts print. Under 1e15 they fit a 64-bit integer exactly,
			// which prints the same digits as "%.0f" several times faster. -0 becomes 0, so no "-0".
			const auto [end, error] = std::to_chars(buffer, buffer + sizeof(buffer), static_cast<long long>(number));
			(void)error;
			return std::string(buffer, end);
		}
		else
		{
			std::snprintf(buffer, sizeof(buffer), "%.14g", number);
		}
		return buffer;
	}

}
