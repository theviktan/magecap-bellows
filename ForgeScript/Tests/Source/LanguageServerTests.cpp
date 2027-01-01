#include "TestFramework.h"

#include "ForgeScript/ForgeScript.h"
#include "ForgeScript/Tools/LanguageServer.h"
#include "ForgeScript/Tools/ProjectPaths.h"
#include "ForgeScript/Tools/ScriptEvents.h"

#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>

// 'forgescript --lsp', driven the way an editor drives it.

using namespace ForgeScript;

namespace {

	const std::filesystem::path c_TestApi = std::filesystem::path(FORGESCRIPT_TEST_SCRIPTS_DIR).parent_path() / "LSP" / "test-api.json";

	// A folder of files for one test, removed again afterwards. Each run gets a new name, so a folder
	// left behind by an earlier run (on Windows, possibly still held open by another program) never
	// has to be deleted first.
	struct TempFolder
	{
		std::filesystem::path Path;

		explicit TempFolder(const std::string& name)
			: Path(std::filesystem::temp_directory_path() / ("forgescript-lsp-" + name + "-" + std::to_string(std::random_device()())))
		{
			std::filesystem::create_directories(Path);
		}

		~TempFolder()
		{
			std::error_code error;
			std::filesystem::remove_all(Path, error);
		}

		void Write(const std::string& relative, const std::string& text) const
		{
			const std::filesystem::path file = Path / relative;
			std::filesystem::create_directories(file.parent_path());
			std::ofstream(file, std::ios::binary) << text;
		}
	};

	// One editor session: sends requests and notifications, keeps every reply.
	struct Session
	{
		LanguageServer Server;
		int NextID = 1;

		explicit Session(bool withApi = true) : Session(withApi ? c_TestApi : std::filesystem::path()) {}

		explicit Session(const std::filesystem::path& api, bool strict = false)
			: Server(LanguageServer::Options { api })
		{
			Json init;
			init.Set("rootUri", "file:///tmp");
			if (strict)
			{
				Json options;
				options.Set("strict", true);
				init.Set("initializationOptions", std::move(options));
			}
			REQUIRE_FALSE(Request("initialize", init).Get("capabilities").IsNull());
			Notify("initialized", Json(Json::Object()));
		}

		std::vector<Json> Send(const std::string& method, const Json& params, bool request)
		{
			Json message;
			message.Set("jsonrpc", "2.0");
			if (request)
				message.Set("id", NextID++);
			message.Set("method", method).Set("params", params);
			return Server.Handle(message);
		}

		Json Request(const std::string& method, const Json& params)
		{
			const std::vector<Json> replies = Send(method, params, true);
			REQUIRE_EQ(replies.size(), static_cast<size_t>(1));
			return replies[0].Find("error") ? replies[0] : replies[0].Get("result");
		}

		std::vector<Json> Notify(const std::string& method, const Json& params)
		{
			return Send(method, params, false);
		}

		// Opens a document and gives back its diagnostics.
		Json Open(const std::string& uri, const std::string& text)
		{
			Json document;
			document.Set("uri", uri).Set("languageId", "forgescript").Set("version", 1).Set("text", text);
			Json params;
			params.Set("textDocument", document);
			return DiagnosticsFor(uri, Notify("textDocument/didOpen", params));
		}

		// Every edit publishes the edited document's diagnostics first, then those of open documents that
		// use it (kept in Dependents).
		Json DiagnosticsFor(const std::string& uri, const std::vector<Json>& replies)
		{
			REQUIRE_FALSE(replies.empty());
			Dependents.clear();
			for (size_t i = 1; i < replies.size(); i++)
				Dependents.push_back(replies[i]);
			CHECK_EQ(replies[0].GetString("method"), std::string("textDocument/publishDiagnostics"));
			CHECK_EQ(replies[0].Get("params").GetString("uri"), uri);
			return replies[0].Get("params").Get("diagnostics");
		}

		std::vector<Json> Dependents;

		Json Change(const std::string& uri, const std::string& text, int version)
		{
			Json document;
			document.Set("uri", uri).Set("version", version);
			Json change;
			change.Set("text", text);
			Json params;
			params.Set("textDocument", document).Set("contentChanges", Json(Json::Array { change }));
			return DiagnosticsFor(uri, Notify("textDocument/didChange", params));
		}

		Json At(const std::string& method, const std::string& uri, int line, int character)
		{
			Json document;
			document.Set("uri", uri);
			Json position;
			position.Set("line", line).Set("character", character);
			Json params;
			params.Set("textDocument", document).Set("position", position);
			return Request(method, params);
		}
	};

	std::vector<std::string> Labels(const Json& items)
	{
		std::vector<std::string> labels;
		for (const Json& item : items.AsArray())
			labels.push_back(item.GetString("label"));
		return labels;
	}

	bool Has(const std::vector<std::string>& labels, const std::string& label)
	{
		return std::find(labels.begin(), labels.end(), label) != labels.end();
	}

	std::string HoverText(const Json& hover)
	{
		return hover.Get("contents").GetString("value");
	}

	int RangeValue(const Json& diagnostic, const char* end, const char* field)
	{
		return static_cast<int>(diagnostic.Get("range").Get(end).Get(field).AsNumber());
	}

}

TEST_CASE("LanguageServerFollowsTheLifecycle")
{
	LanguageServer server(LanguageServer::Options {});
	auto send = [&server](const std::string& text)
	{
		Json message;
		std::string error;
		REQUIRE(Json::Parse(text, message, error));
		return server.Handle(message);
	};

	std::vector<Json> early = send(R"({"jsonrpc":"2.0","id":1,"method":"textDocument/hover","params":{}})");
	REQUIRE_EQ(early.size(), static_cast<size_t>(1));
	CHECK_EQ(early[0].Get("error").Get("code").AsNumber(), -32002.0);

	std::vector<Json> init = send(R"({"jsonrpc":"2.0","id":"first","method":"initialize","params":{"capabilities":{}}})");
	REQUIRE_EQ(init.size(), static_cast<size_t>(1));
	CHECK_EQ(init[0].GetString("id"), std::string("first"));
	const Json& capabilities = init[0].Get("result").Get("capabilities");
	CHECK_EQ(capabilities.Get("textDocumentSync").Get("change").AsNumber(), 1.0);
	CHECK(capabilities.Get("hoverProvider").AsBool());
	CHECK(capabilities.Get("documentSymbolProvider").AsBool());
	CHECK_EQ(capabilities.Get("signatureHelpProvider").Get("triggerCharacters").AsArray().size(), static_cast<size_t>(2));
	CHECK(capabilities.Get("definitionProvider").AsBool());
	CHECK_EQ(capabilities.Get("completionProvider").Get("triggerCharacters").AsArray()[0].AsString(), std::string("."));
	CHECK_EQ(init[0].Get("result").Get("serverInfo").GetString("name"), std::string("forgescript"));
	// Editors and MageCap Forge read these (the Contracts' "forgescript --lsp" and "ForgeScript version" rows):
	// positions count UTF-16 code units, and the version is the one --version prints.
	CHECK_EQ(capabilities.GetString("positionEncoding"), std::string("utf-16"));
	CHECK_EQ(init[0].Get("result").Get("serverInfo").GetString("version"), std::string(FORGESCRIPT_VERSION));

	CHECK(send(R"({"jsonrpc":"2.0","method":"initialized","params":{}})").empty());
	CHECK(send(R"({"jsonrpc":"2.0","method":"$/cancelRequest","params":{"id":4}})").empty());
	std::vector<Json> unknown = send(R"({"jsonrpc":"2.0","id":2,"method":"workspace/symbol","params":{}})");
	CHECK_EQ(unknown[0].Get("error").Get("code").AsNumber(), -32601.0);

	std::vector<Json> shutdown = send(R"({"jsonrpc":"2.0","id":3,"method":"shutdown"})");
	CHECK(shutdown[0].Get("result").IsNull());
	CHECK_EQ(send(R"({"jsonrpc":"2.0","id":4,"method":"textDocument/hover","params":{}})")[0].Get("error").Get("code").AsNumber(), -32600.0);
	CHECK_FALSE(server.ExitRequested());
	send(R"({"jsonrpc":"2.0","method":"exit"})");
	CHECK(server.ExitRequested());
	CHECK_EQ(server.ExitCode(), 0);

	// Exit without shutdown means something went wrong.
	LanguageServer abrupt(LanguageServer::Options {});
	Json exit;
	exit.Set("jsonrpc", "2.0").Set("method", "exit");
	abrupt.Handle(exit);
	CHECK_EQ(abrupt.ExitCode(), 1);
}

TEST_CASE("LanguageServerReadsAndWritesFramedMessages")
{
	std::string input;
	auto frame = [&input](const std::string& body) { input += "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body; };
	frame(R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{}})");
	frame("{not json");
	frame(R"({"jsonrpc":"2.0","id":2,"method":"shutdown"})");
	frame(R"({"jsonrpc":"2.0","method":"exit"})");
	frame(R"({"jsonrpc":"2.0","id":3,"method":"shutdown"})");

	std::istringstream in(input);
	std::ostringstream out;
	LanguageServer server(LanguageServer::Options {});
	CHECK_EQ(server.Run(in, out), 0);

	std::istringstream replies(out.str());
	std::vector<Json> messages;
	std::string body;
	while (LanguageServer::ReadMessage(replies, body))
	{
		Json message;
		std::string error;
		REQUIRE(Json::Parse(body, message, error));
		messages.push_back(message);
	}
	// initialize, the parse error, shutdown; nothing after exit.
	REQUIRE_EQ(messages.size(), static_cast<size_t>(3));
	CHECK_EQ(messages[1].Get("error").Get("code").AsNumber(), -32700.0);
	CHECK(messages[1].Get("id").IsNull());
	CHECK(messages[2].Get("result").IsNull());

	// A header without a length, or a body shorter than promised, ends the session.
	std::istringstream broken("Content-Type: x\r\n\r\n{}");
	CHECK_FALSE(LanguageServer::ReadMessage(broken, body));
	std::istringstream shortBody("Content-Length: 50\r\n\r\n{}");
	CHECK_FALSE(LanguageServer::ReadMessage(shortBody, body));
}

TEST_CASE("LanguageServerConvertsFileUris")
{
	std::filesystem::path path;
	REQUIRE(LanguageServer::UriToPath("file:///home/ron/My%20Game/Scripts/a.forge", path));
	CHECK_EQ(path.generic_string(), std::string("/home/ron/My Game/Scripts/a.forge"));
	REQUIRE(LanguageServer::UriToPath("file:///C:/Games/Hero%27s%20Quest/main.forge", path));
	CHECK_EQ(path.generic_string(), std::string("C:/Games/Hero's Quest/main.forge"));
	REQUIRE(LanguageServer::UriToPath("file:///c%3A/Games/main.forge", path));
	CHECK_EQ(path.generic_string(), std::string("c:/Games/main.forge"));
	CHECK_FALSE(LanguageServer::UriToPath("untitled:Untitled-1", path));

	CHECK_EQ(LanguageServer::PathToUri("/home/ron/My Game/a.forge"), std::string("file:///home/ron/My%20Game/a.forge"));
	CHECK_EQ(LanguageServer::PathToUri("C:/Games/Hero's Quest/main.forge"), std::string("file:///C:/Games/Hero%27s%20Quest/main.forge"));
	REQUIRE(LanguageServer::UriToPath(LanguageServer::PathToUri("/tmp/a b/%c.forge"), path));
	CHECK_EQ(path.generic_string(), std::string("/tmp/a b/%c.forge"));
}

TEST_CASE("LanguageServerKeepsPathsInUtf8")
{
	// Text in URIs and scripts is UTF-8 on every system, also where paths are not (Windows).
	const std::string name = "C:/Users/Jos\xC3\xA9/Games/main.forge";
	CHECK_EQ(GenericPathToUtf8(PathFromUtf8(name)), name);
	std::filesystem::path path;
	REQUIRE(LanguageServer::UriToPath("file:///C:/Users/Jos%C3%A9/Games/main.forge", path));
	CHECK_EQ(GenericPathToUtf8(path), name);
	CHECK_EQ(LanguageServer::PathToUri(PathFromUtf8(name)), std::string("file:///C:/Users/Jos%C3%A9/Games/main.forge"));
	CHECK_EQ(PathToUtf8(ResolveUsePath(PathFromUtf8("/games"), "Scripts/Caf\xC3\xA9").filename()), std::string("Caf\xC3\xA9.forge"));
	// Bytes that aren't UTF-8 (a damaged URI or name) become U+FFFD instead of throwing, as Windows did.
	CHECK_EQ(PathToUtf8(PathFromUtf8("a\xFF" "b\xE5")), std::string("a\xEF\xBF\xBD" "b\xEF\xBF\xBD"));
	CHECK(ResolveUsePath(PathFromUtf8("/games"), "help\xE5\x10" "ers").empty());
}

TEST_CASE("LanguageServerPublishesDiagnosticsInUtf16")
{
	TempFolder folder("diagnostics");
	Session session;
	const std::string uri = LanguageServer::PathToUri(folder.Path / "game.forge");

	// The emoji is two UTF-16 units and four bytes, so byte and UTF-16 columns differ after it.
	const Json diagnostics = session.Open(uri, "say \"\xf0\x9f\x98\x80\"\nset to 5\nsay \"\xf0\x9f\x98\x80\" + * 2\n");
	REQUIRE_EQ(diagnostics.AsArray().size(), static_cast<size_t>(2));
	const Json& first = diagnostics.AsArray()[0];
	CHECK_EQ(RangeValue(first, "start", "line"), 1);
	CHECK_EQ(RangeValue(first, "start", "character"), 4);
	CHECK_EQ(RangeValue(first, "end", "character"), 8);
	CHECK_EQ(first.Get("severity").AsNumber(), 1.0);
	CHECK_EQ(first.GetString("source"), std::string("forgescript"));
	const Json& second = diagnostics.AsArray()[1];
	CHECK_EQ(RangeValue(second, "start", "line"), 2);
	// "say "😀" + " is 13 bytes but 11 UTF-16 units; the line is 16 bytes, 14 units.
	CHECK_EQ(RangeValue(second, "start", "character"), 11);
	CHECK_EQ(RangeValue(second, "end", "character"), 14);

	CHECK(session.Change(uri, "say \"fixed\"\n", 2).AsArray().empty());

	Json document;
	document.Set("uri", uri);
	Json params;
	params.Set("textDocument", document);
	const std::vector<Json> closed = session.Notify("textDocument/didClose", params);
	REQUIRE_EQ(closed.size(), static_cast<size_t>(1));
	CHECK(closed[0].Get("params").Get("diagnostics").AsArray().empty());
	CHECK(session.At("textDocument/hover", uri, 0, 1).IsNull());
}

TEST_CASE("LanguageServerKnowsEnginePhrasesFromTheApiFile")
{
	TempFolder folder("phrases");
	const std::string script = "set shot to save screenshot to \"bug.png\"\n";
	Session withApi;
	CHECK(withApi.Open(LanguageServer::PathToUri(folder.Path / "a.forge"), script).AsArray().empty());

	// A phrase that yields to calls compiles like the engine's: "hide(1, 2)" is a call to a function named
	// hide, as before the phrase existed, and "hide panel" is the phrase.
	CHECK(withApi.Open(LanguageServer::PathToUri(folder.Path / "b.forge"), "set panel to 1\nhide panel\nhide(1, 2)\n").AsArray().empty());

	// Without the file the phrase is unknown, the same as a checker without the engine.
	Session withoutApi(false);
	CHECK_FALSE(withoutApi.Open(LanguageServer::PathToUri(folder.Path / "a.forge"), script).AsArray().empty());

	// A broken API file is reported once, and the server still works.
	TempFolder broken("broken-api");
	broken.Write("api.json", "{ not json");
	LanguageServer server(LanguageServer::Options { broken.Path / "api.json" });
	Json init;
	init.Set("jsonrpc", "2.0").Set("id", 1).Set("method", "initialize").Set("params", Json(Json::Object()));
	const std::vector<Json> replies = server.Handle(init);
	REQUIRE_EQ(replies.size(), static_cast<size_t>(2));
	CHECK_EQ(replies[1].GetString("method"), std::string("window/logMessage"));
	CHECK(replies[1].Get("params").GetString("message").find("not valid JSON") != std::string::npos);
}

TEST_CASE("LanguageServerOffersABuiltInTheEngineAlsoHasOnce")
{
	// real_time is a ForgeScript built-in and an engine function: completion lists it once, as the
	// engine's, which is the one that runs in the game.
	TempFolder folder("engine-builtin");
	folder.Write("api.json", "{ \"functions\": [ { \"name\": \"real_time\", \"params\": [], \"returns\": \"float\", "
		"\"doc\": \"Real-world seconds.\" } ], \"types\": [], \"phrases\": [] }");
	LanguageServer server(LanguageServer::Options { folder.Path / "api.json" });
	auto request = [&server](int id, const std::string& method, const Json& params)
	{
		Json message;
		message.Set("jsonrpc", "2.0").Set("id", id).Set("method", method).Set("params", params);
		for (const Json& reply : server.Handle(message))
		{
			if (!reply.Get("id").IsNull())
				return reply.Get("result");
		}
		return Json();
	};
	request(1, "initialize", Json(Json::Object()));
	const std::string uri = "file:///tmp/engine-builtin.forge";
	Json document;
	document.Set("uri", uri).Set("languageId", "forgescript").Set("version", 1).Set("text", "say real_t\n");
	Json open;
	open.Set("jsonrpc", "2.0").Set("method", "textDocument/didOpen").Set("params", Json().Set("textDocument", document));
	server.Handle(open);
	Json where;
	where.Set("uri", uri);
	Json position;
	position.Set("line", 0).Set("character", 10);
	Json params;
	params.Set("textDocument", where).Set("position", position);
	const Json result = request(2, "textDocument/completion", params);
	const Json& items = result.IsArray() ? result : result.Get("items");
	int realTime = 0;
	for (const Json& entry : items.AsArray())
	{
		if (entry.GetString("label") == "real_time")
			realTime++;
	}
	CHECK_EQ(realTime, 1);
}

TEST_CASE("LanguageServerResolvesUseLikeTheEngine")
{
	TempFolder project("project");
	project.Write("Game.bproject", "{ \"Name\": \"Game\", \"AssetDirectory\": \"Content\" }");
	project.Write("Content/Scripts/Helpers.forge", "# Doubles a number.\nfunction double(n)\n\treturn n * 2\nend\n");
	Session session;
	const std::filesystem::path main = project.Path / "Content/Scripts/Main.forge";
	const std::string mainUri = LanguageServer::PathToUri(main);

	CHECK(session.Open(mainUri, "use \"Scripts/Helpers\"\nsay double(2)\n").AsArray().empty());

	// A missing script is a mistake on its 'use' line.
	const Json missing = session.Change(mainUri, "say 1\nuse \"Scripts/Nowhere\"\n", 2);
	REQUIRE_EQ(missing.AsArray().size(), static_cast<size_t>(1));
	CHECK_EQ(RangeValue(missing.AsArray()[0], "start", "line"), 1);
	CHECK_EQ(missing.AsArray()[0].GetString("message"), std::string("Could not find the script \"Scripts/Nowhere\" to use."));

	// An open helper's unsaved text wins over the file: its new phrase is known to Main.
	session.Open(LanguageServer::PathToUri(project.Path / "Content/Scripts/Helpers.forge"),
		"function double(n)\n\treturn n * 2\nend\nphrase cheer (who)\n\tsay who\nend\n");
	CHECK(session.Change(mainUri, "use \"Scripts/Helpers\"\ncheer \"team\"\n", 3).AsArray().empty());
}

TEST_CASE("LanguageServerShowsMistakesOfUsedScriptsOnTheUseLine")
{
	// The folder name is not ASCII, so this also checks that paths stay UTF-8 from URI to file.
	TempFolder project("used-mistakes-Jos\xC3\xA9");
	project.Write("Game.bproject", "{ \"Name\": \"Game\" }");
	project.Write("Assets/Scripts/Broken.forge", "function f()\n\tadd 1 to\nend\nsay 1 + * 2\n");
	project.Write("Assets/Scripts/Fine.forge", "function g()\n\treturn 1\nend\n");
	Session session;
	const std::string uri = LanguageServer::PathToUri(project.Path / "Assets/Scripts/Main.forge");

	const Json diagnostics = session.Open(uri, "use \"Scripts/Fine\"\nuse \"Scripts/Broken\"\nsay 1\n");
	REQUIRE_EQ(diagnostics.AsArray().size(), static_cast<size_t>(1));
	const Json& used = diagnostics.AsArray()[0];
	CHECK_EQ(RangeValue(used, "start", "line"), 1);
	CHECK_EQ(RangeValue(used, "start", "character"), 4);
	CHECK_EQ(RangeValue(used, "end", "character"), 20);
	const std::string message = used.GetString("message");
	CHECK_EQ(message.rfind("Broken.forge line 2: ", 0), static_cast<size_t>(0));
	CHECK(message.ends_with(" (and 1 more mistake)"));

	// Fixing the used script in the editor, before saving, clears the mistake in Main.
	const std::string brokenUri = LanguageServer::PathToUri(project.Path / "Assets/Scripts/Broken.forge");
	CHECK(session.Open(brokenUri, "function f()\n\treturn 1\nend\n").AsArray().empty());
	CHECK(session.Change(uri, "use \"Scripts/Fine\"\nuse \"Scripts/Broken\"\nsay 1\n", 2).AsArray().empty());

	// Breaking it again, unsaved, shows one mistake without the count.
	session.Change(brokenUri, "say 1 + * 2\n", 2);
	const Json again = session.Change(uri, "use \"Scripts/Broken\" as b\n", 3);
	REQUIRE_EQ(again.AsArray().size(), static_cast<size_t>(1));
	CHECK_EQ(again.AsArray()[0].GetString("message").rfind("Broken.forge line 1: ", 0), static_cast<size_t>(0));
	CHECK_EQ(again.AsArray()[0].GetString("message").find("more mistake"), std::string::npos);

	// A script that uses itself is not checked twice.
	CHECK(session.Change(brokenUri, "use \"Scripts/Broken\"\nsay 1\n", 3).AsArray().empty());
}

TEST_CASE("LanguageServerCompletesNames")
{
	TempFolder project("completion");
	project.Write("Game.bproject", "{ \"Name\": \"Game\" }");
	project.Write("Assets/Scripts/Helpers.forge", "function double(n)\n\treturn n * 2\nend\nconstant LIMIT is 3\n");
	Session session;
	const std::string uri = LanguageServer::PathToUri(project.Path / "Assets/Scripts/Main.forge");
	session.Open(uri,
		"use \"Scripts/Helpers\" as helpers\n"
		"# How fast the hero runs.\n"
		"set speed to 2.0\n"
		"kind Enemy\n\tset health to 10\n\tfunction hurt(amount)\n\t\ttake amount from my health\n\tend\nend\n"
		"phrase heal (target) by (amount)\n\tadd amount to target.health\nend\n"
		"when update with delta\n"
		"\tsay sp\n"
		"\tself.\n"
		"\tsay my \n"
		"\thelpers.\n"
		"\tsay \"x\".up\n"
		"end\n");

	const std::vector<std::string> general = Labels(session.At("textDocument/completion", uri, 13, 7));
	CHECK(Has(general, "speed"));
	CHECK(Has(general, "Enemy"));
	CHECK(Has(general, "heal (target) by (amount)"));
	CHECK(Has(general, "delta"));
	CHECK(Has(general, "helpers"));
	CHECK(Has(general, "when"));
	CHECK(Has(general, "print"));
	CHECK(Has(general, "random item from (items)"));
	CHECK(Has(general, "find_entity"));
	CHECK(Has(general, "Entity"));
	CHECK(Has(general, "save screenshot to (path)"));
	CHECK_FALSE(Has(general, "hurt"));  // a kind's function, offered after a '.'
	CHECK_FALSE(Has(general, "double")); // only through 'helpers.'

	// Phrases insert their words up to the first value.
	const Json completions = session.At("textDocument/completion", uri, 13, 7);
	for (const Json& item : completions.AsArray())
	{
		if (item.GetString("label") == "heal (target) by (amount)")
			CHECK_EQ(item.GetString("insertText"), std::string("heal "));
		if (item.GetString("label") == "speed")
			CHECK(item.Get("documentation").GetString("value").find("How fast the hero runs.") != std::string::npos);
	}

	// 'self' is the entity, so only the Entity's members.
	const std::vector<std::string> self = Labels(session.At("textDocument/completion", uri, 14, 6));
	REQUIRE_FALSE(self.empty());
	CHECK_EQ(self[0], std::string("position"));
	CHECK(Has(self, "translate"));
	CHECK_FALSE(Has(self, "upper"));
	CHECK_FALSE(Has(self, "hurt"));

	const std::vector<std::string> my = Labels(session.At("textDocument/completion", uri, 15, 8));
	CHECK(Has(my, "position"));
	CHECK_FALSE(Has(my, "upper"));

	const std::vector<std::string> alias = Labels(session.At("textDocument/completion", uri, 16, 9));
	CHECK_EQ(alias, std::vector<std::string>{ "double", "LIMIT" });

	CHECK(Has(Labels(session.At("textDocument/completion", uri, 17, 13)), "upper"));
}

TEST_CASE("LanguageServerNarrowsCompletionToWhatAValueIs")
{
	Session session;
	const std::string uri = "file:///tmp/narrow.forge";
	session.Open(uri,
		"kind Creature\n\tset health to 10\n\tfunction hurt(amount)\n\t\ttake amount from my health\n\tend\nend\n" // 1-6
		"kind Dragon extends Creature\n\tset fire to 5\n\tfunction roar()\n\t\tsay \"roar\"\n\tend\nend\n"           // 7-12
		"function check(thing)\n"                    // 13
		"\tset hero to find_entity(\"Hero\")\n"       // 14
		"\tset same to hero\n"                        // 15
		"\tset moved to my transform\n"               // 16
		"\tset turned to hero.transform\n"            // 17
		"\tset name to \"Rex\"\n"                     // 18
		"\tset bag to []\n"                           // 19
		"\tset found to find_entities()\n"            // 20
		"\tset beast to new Dragon()\n"               // 21
		"\tset count to 3\n"                          // 22
		"\tsay hero.\n"                               // 23
		"\tsay same.\n"                               // 24
		"\tsay moved.\n"                              // 25
		"\tsay turned.\n"                             // 26
		"\tsay name.\n"                               // 27
		"\tsay bag.\n"                                // 28
		"\tsay found.\n"                              // 29
		"\tsay beast.\n"                              // 30
		"\tsay count.\n"                              // 31
		"\tsay thing.\n"                              // 32
		"end\n");

	auto at = [&](int line, int character) { return Labels(session.At("textDocument/completion", uri, line - 1, character)); };
	const std::vector<std::string> entity { "position", "id", "translate", "transform", "tint" };
	// Set straight from an engine function that returns an Entity (or nothing).
	CHECK_EQ(at(23, 10), entity);
	// Set from another variable.
	CHECK_EQ(at(24, 10), entity);
	// Set from an engine property: 'my transform' and 'hero.transform'.
	CHECK_EQ(at(25, 11), (std::vector<std::string> { "scale", "rotation" }));
	CHECK_EQ(at(26, 12), (std::vector<std::string> { "scale", "rotation" }));
	// Built-in kinds of value get their own methods only.
	const std::vector<std::string> text = at(27, 10);
	CHECK(Has(text, "upper"));
	CHECK_FALSE(Has(text, "add"));
	CHECK_FALSE(Has(text, "position"));
	const std::vector<std::string> list = at(28, 9);
	CHECK(Has(list, "add"));
	CHECK_FALSE(Has(list, "upper"));
	CHECK(Has(at(29, 11), "add")); // list[Entity] is a list
	// A kind's fields and functions, and those of the kind it extends.
	const std::vector<std::string> beast = at(30, 11);
	CHECK(Has(beast, "fire"));
	CHECK(Has(beast, "roar"));
	CHECK(Has(beast, "health"));
	CHECK(Has(beast, "hurt"));
	CHECK_FALSE(Has(beast, "upper"));
	// Numbers have nothing after a '.'.
	CHECK(at(31, 11).empty());
	// A parameter could be anything, so everything is offered.
	const std::vector<std::string> thing = at(32, 11);
	CHECK(Has(thing, "position"));
	CHECK(Has(thing, "upper"));
	CHECK(Has(thing, "scale"));
}

TEST_CASE("LanguageServerCompletesTheCollectionsMethods")
{
	Session session;
	const std::string uri = "file:///tmp/collections.forge";
	session.Open(uri,
		"set board to grid(8, 8, \"empty\")\n" // 1
		"set turns to queue()\n"               // 2
		"set open to priority_queue()\n"       // 3
		"set seen to set_of([[1, 1]])\n"       // 4
		"function queue()\n"                   // 5
		"\treturn [1]\n"                       // 6
		"end\n"                                // 7
		"say board.\n"                         // 8
		"say turns.\n"                         // 9
		"say open.\n"                          // 10
		"say seen.\n");                        // 11
	auto at = [&](int line, int character) { return Labels(session.At("textDocument/completion", uri, line - 1, character)); };
	const std::vector<std::string> board = at(8, 10);
	CHECK(Has(board, "neighbors"));
	CHECK(Has(board, "width"));
	CHECK_FALSE(Has(board, "upper"));
	CHECK_FALSE(Has(board, "union"));
	// The script's own queue() makes a list, so turns gets everything, list methods among them.
	const std::vector<std::string> turns = at(9, 10);
	CHECK(Has(turns, "add"));
	CHECK(Has(turns, "upper"));
	const std::vector<std::string> open = at(10, 9);
	CHECK(Has(open, "peek"));
	CHECK_FALSE(Has(open, "neighbors"));
	const std::vector<std::string> seen = at(11, 9);
	CHECK(Has(seen, "union"));
	CHECK(Has(seen, "to_list"));
	CHECK_FALSE(Has(seen, "peek"));
	CHECK_NE(HoverText(session.At("textDocument/hover", uri, 0, 14)).find("grid(width, height, fill)"), std::string::npos);
}

TEST_CASE("LanguageServerShowsForgeScriptTypeNames")
{
	Session session;
	const std::string uri = "file:///tmp/types.forge";
	session.Open(uri, "say find_entities()\nset e to find_entity(\"a\")\nsay e.tint\nsay e.transform.rotation\n");
	CHECK_NE(HoverText(session.At("textDocument/hover", uri, 0, 6)).find("find_entities(tag: text or nothing = nothing) -> list of Entity"), std::string::npos);
	CHECK_NE(HoverText(session.At("textDocument/hover", uri, 2, 8)).find("Entity.tint: color or list of number"), std::string::npos);
	const Json items = session.At("textDocument/completion", uri, 3, 6);
	bool sawTranslate = false;
	for (const Json& item : items.AsArray())
	{
		if (item.GetString("label") == "translate")
		{
			sawTranslate = true;
			CHECK_EQ(item.GetString("detail"), std::string("Entity.translate(offset: vector) -> nothing"));
		}
		if (item.GetString("label") == "id")
			CHECK_EQ(item.GetString("detail"), std::string("Entity.id: text (read-only)"));
	}
	CHECK(sawTranslate);
}

TEST_CASE("LanguageServerUpdatesScriptsThatUseAChangedScript")
{
	TempFolder project("dependents");
	project.Write("Game.bproject", "{ \"Name\": \"Game\" }");
	project.Write("Assets/Scripts/Helpers.forge", "function f()\n\tadd 1 to\nend\n");
	Session session;
	const std::string mainUri = LanguageServer::PathToUri(project.Path / "Assets/Scripts/Main.forge");
	const std::string otherUri = LanguageServer::PathToUri(project.Path / "Assets/Scripts/Other.forge");
	const std::string helpersUri = LanguageServer::PathToUri(project.Path / "Assets/Scripts/Helpers.forge");
	REQUIRE_EQ(session.Open(mainUri, "use \"Scripts/Helpers\"\nsay 1\n").AsArray().size(), static_cast<size_t>(1));
	session.Open(otherUri, "say 2\n");

	// Fixing Helpers in its tab, unsaved, clears Main's use line right away; Other is left alone.
	CHECK(session.Open(helpersUri, "function f()\n\treturn 1\nend\n").AsArray().empty());
	REQUIRE_EQ(session.Dependents.size(), static_cast<size_t>(1));
	CHECK_EQ(session.Dependents[0].Get("params").GetString("uri"), mainUri);
	CHECK(session.Dependents[0].Get("params").Get("diagnostics").AsArray().empty());

	// Breaking it again marks Main again.
	session.Change(helpersUri, "say 1 + * 2\n", 2);
	REQUIRE_EQ(session.Dependents.size(), static_cast<size_t>(1));
	CHECK_EQ(session.Dependents[0].Get("params").Get("diagnostics").AsArray().size(), static_cast<size_t>(1));

	// Closing Helpers without saving: Main goes back to the file on disk, which still has its mistake.
	Json document;
	document.Set("uri", helpersUri);
	Json params;
	params.Set("textDocument", document);
	const std::vector<Json> closed = session.Notify("textDocument/didClose", params);
	REQUIRE_EQ(closed.size(), static_cast<size_t>(2));
	CHECK_EQ(closed[0].Get("params").GetString("uri"), helpersUri);
	CHECK_EQ(closed[1].Get("params").GetString("uri"), mainUri);
	CHECK_EQ(closed[1].Get("params").Get("diagnostics").AsArray().size(), static_cast<size_t>(1));

	// Editing Main itself publishes only Main.
	session.Change(mainUri, "use \"Scripts/Helpers\"\nsay 3\n", 2);
	CHECK(session.Dependents.empty());
}

TEST_CASE("LanguageServerShowsHoverHelp")
{
	TempFolder folder("hover");
	Session session;
	const std::string uri = LanguageServer::PathToUri(folder.Path / "hero.forge");
	session.Open(uri,
		"# Moves the hero.\n# Takes the distance in meters.\n"
		"function walk(distance)\n\tsay distance\nend\n"
		"walk(3)\n"
		"repeat 2 times\n\tsay sqrt(4)\nend\n"
		"set hero to find_entity(\"Hero\")\n"
		"say hero.position\n"
		"say \"a\".upper()\n"
		"say random item from [1, 2]\n"
		"set shot to save screenshot to \"a.png\"\n");

	const std::string walk = HoverText(session.At("textDocument/hover", uri, 5, 1));
	CHECK(walk.find("function walk(distance)") != std::string::npos);
	CHECK(walk.find("Moves the hero.\nTakes the distance in meters.") != std::string::npos);

	CHECK(HoverText(session.At("textDocument/hover", uri, 6, 2)).find("Runs a block a number of times") != std::string::npos);
	CHECK(HoverText(session.At("textDocument/hover", uri, 7, 6)).find("sqrt(x)") != std::string::npos);
	CHECK(HoverText(session.At("textDocument/hover", uri, 9, 13)).find("find_entity(name: text) -> Entity or nothing") != std::string::npos);
	CHECK(HoverText(session.At("textDocument/hover", uri, 10, 10)).find("Entity.position: vector") != std::string::npos);
	CHECK(HoverText(session.At("textDocument/hover", uri, 11, 9)).find("text.upper()") != std::string::npos);
	CHECK(HoverText(session.At("textDocument/hover", uri, 12, 5)).find("random item from (items)") != std::string::npos);
	CHECK(HoverText(session.At("textDocument/hover", uri, 13, 13)).find("save screenshot to (path) -> text") != std::string::npos);
	// Any of a phrase's own words explains it: "item" and "screenshot" here.
	CHECK(HoverText(session.At("textDocument/hover", uri, 12, 12)).find("random item from (items)") != std::string::npos);
	CHECK(HoverText(session.At("textDocument/hover", uri, 13, 18)).find("save screenshot to (path) -> text") != std::string::npos);

	const Json hover = session.At("textDocument/hover", uri, 5, 2);
	CHECK_EQ(hover.Get("range").Get("start").Get("character").AsNumber(), 0.0);
	CHECK_EQ(hover.Get("range").Get("end").Get("character").AsNumber(), 4.0);
	CHECK(session.At("textDocument/hover", uri, 5, 4).IsNull() == false);
	CHECK(session.At("textDocument/hover", uri, 99, 0).IsNull());
}

TEST_CASE("LanguageServerExplainsTheEnginePhraseOnTheLine")
{
	// Engine phrases that share their first word, like Bellows 0.6.0's tween phrases.
	TempFolder folder("phrase-hover");
	folder.Write("api.json", "{ \"functions\": [], \"types\": [], \"phrases\": ["
		"{ \"pattern\": \"move (entity) to (position) over (seconds) seconds\", \"doc\": \"Moves it.\", \"returns\": \"Tween\", \"yields_to_calls\": true },"
		"{ \"pattern\": \"move (entity) to (position) over (seconds) second\", \"doc\": \"Moves it.\", \"returns\": \"Tween\", \"yields_to_calls\": true },"
		"{ \"pattern\": \"move (entity) to (position) over (seconds) seconds with (style)\", \"doc\": \"Moves it, eased.\", \"returns\": \"Tween\", \"yields_to_calls\": true },"
		"{ \"pattern\": \"move (entity) by (offset) over (seconds) seconds\", \"doc\": \"Moves it by.\", \"returns\": \"Tween\", \"yields_to_calls\": true } ] }");
	Session session(folder.Path / "api.json");
	const std::string uri = "file:///tmp/phrases.forge";
	session.Open(uri,
		"set door to 1\n"
		"move door to 5 over 2 seconds\n"              // 1
		"move door to 5 over 1 second\n"               // 2
		"move door to 5 over 2 seconds with \"out\"\n" // 3
		"set t to move door by 3 over 2 seconds\n"     // 4
		"set move to 4\n");                            // 5
	auto hover = [&session, &uri](int line, int character) { return HoverText(session.At("textDocument/hover", uri, line, character)); };

	// Only the pattern the line is: "seconds", not "second"; the plain one, not "with".
	std::string text = hover(1, 1);
	CHECK_NE(text.find("move (entity) to (position) over (seconds) seconds -> Tween"), std::string::npos);
	CHECK_EQ(text.find("second\n"), std::string::npos);
	CHECK_EQ(text.find("with (style)"), std::string::npos);
	CHECK_EQ(text.find("by (offset)"), std::string::npos);
	CHECK_NE(hover(2, 23).find("over (seconds) second -> Tween"), std::string::npos);
	// With 'with', the pattern that uses all the words.
	text = hover(3, 1);
	CHECK_NE(text.find("seconds with (style) -> Tween"), std::string::npos);
	CHECK_EQ(text.find("Moves it.\n"), std::string::npos);
	// Any of its words explains it, also when the phrase is a value.
	CHECK_NE(hover(4, 19).find("move (entity) by (offset)"), std::string::npos);
	// A variable that happens to be called 'move' isn't the phrase.
	CHECK_EQ(hover(5, 5).find("move (entity)"), std::string::npos);
}

TEST_CASE("LanguageServerGoesToDefinitions")
{
	TempFolder project("definition");
	project.Write("Game.bproject", "{ \"Name\": \"Game\" }");
	project.Write("Assets/Scripts/Helpers.forge", "\nfunction double(n)\n\treturn n * 2\nend\n");
	Session session;
	const std::string uri = LanguageServer::PathToUri(project.Path / "Assets/Scripts/Main.forge");
	session.Open(uri,
		"use \"Scripts/Helpers\"\n"
		"use \"Scripts/Helpers\" as h\n"
		"function walk(steps)\n\tsay steps\nend\n"
		"walk(double(2))\n"
		"say h.double(1)\n");

	const Json local = session.At("textDocument/definition", uri, 5, 1);
	CHECK_EQ(local.GetString("uri"), uri);
	CHECK_EQ(local.Get("range").Get("start").Get("line").AsNumber(), 2.0);
	CHECK_EQ(local.Get("range").Get("start").Get("character").AsNumber(), 9.0);

	const Json parameter = session.At("textDocument/definition", uri, 3, 6);
	CHECK_EQ(parameter.Get("range").Get("start").Get("line").AsNumber(), 2.0);
	CHECK_EQ(parameter.Get("range").Get("start").Get("character").AsNumber(), 14.0);

	const std::string helpersUri = LanguageServer::PathToUri(project.Path / "Assets/Scripts/Helpers.forge");
	const Json used = session.At("textDocument/definition", uri, 5, 7);
	CHECK_EQ(used.GetString("uri"), helpersUri);
	CHECK_EQ(used.Get("range").Get("start").Get("line").AsNumber(), 1.0);
	CHECK_EQ(session.At("textDocument/definition", uri, 6, 7).GetString("uri"), helpersUri);
	CHECK(session.At("textDocument/definition", uri, 6, 1).IsNull());

	// On the path of a 'use' line: the start of that script, inside or after the quotes' first word.
	for (int character : { 5, 12, 15 })
	{
		const Json script = session.At("textDocument/definition", uri, 0, character);
		CHECK_EQ(script.GetString("uri"), helpersUri);
		CHECK_EQ(script.Get("range").Get("start").Get("line").AsNumber(), 0.0);
	}
	CHECK(session.At("textDocument/definition", uri, 0, 1).Get("uri").IsNull());
	session.Change(uri, "use \"Scripts/Nowhere\"\n", 2);
	CHECK(session.At("textDocument/definition", uri, 0, 8).IsNull());
}

namespace {

	// textDocument/rename or prepareRename at a position; an error reply's message in outError.
	Json RenameAt(Session& session, const std::string& method, const std::string& uri, int line, int character,
		const std::string& newName, std::string& outError)
	{
		Json document;
		document.Set("uri", uri);
		Json position;
		position.Set("line", line).Set("character", character);
		Json params;
		params.Set("textDocument", document).Set("position", position).Set("newName", newName);
		const Json reply = session.Request(method, params);
		outError = reply.Find("error") ? reply.Get("error").GetString("message") : "";
		return reply.Find("error") ? Json() : reply;
	}

	// Where the edits of a rename go, as "line:character-character" for each, in order.
	std::vector<std::string> EditSpans(const Json& edit, const std::string& uri)
	{
		std::vector<std::string> spans;
		for (const Json& change : edit.Get("changes").Get(uri).AsArray())
		{
			const Json& range = change.Get("range");
			spans.push_back(std::to_string(static_cast<int>(range.Get("start").Get("line").AsNumber())) + ":" +
				std::to_string(static_cast<int>(range.Get("start").Get("character").AsNumber())) + "-" +
				std::to_string(static_cast<int>(range.Get("end").Get("character").AsNumber())));
		}
		return spans;
	}

}

TEST_CASE("LanguageServerFindsEveryUseOfAName")
{
	Session session;
	const std::string uri = "file:///tmp/references.forge";
	session.Open(uri,
		"set score to 0\n"                    // 0
		"function grow(amount)\n"             // 1
		"\tset score to score + amount\n"     // 2
		"\treturn amount\n"                   // 3
		"end\n"
		"function shrink(amount)\n"           // 5
		"\treturn amount - 1\n"               // 6
		"end\n"
		"grow(2)\n");                         // 8

	// Each 'amount' is its own: the one of grow is not the one of shrink.
	Json locations = session.At("textDocument/references", uri, 3, 9);
	REQUIRE_EQ(locations.AsArray().size(), static_cast<size_t>(3));
	CHECK_EQ(locations.AsArray()[0].Get("range").Get("start").Get("line").AsNumber(), 1.0);
	CHECK_EQ(locations.AsArray()[0].Get("range").Get("start").Get("character").AsNumber(), 14.0);
	CHECK_EQ(locations.AsArray()[2].Get("range").Get("start").Get("line").AsNumber(), 3.0);
	CHECK_EQ(session.At("textDocument/references", uri, 6, 8).AsArray().size(), static_cast<size_t>(2));

	// A script-level name, from where it is made and where it is used.
	CHECK_EQ(session.At("textDocument/references", uri, 0, 4).AsArray().size(), static_cast<size_t>(3));
	CHECK_EQ(session.At("textDocument/references", uri, 8, 2).AsArray().size(), static_cast<size_t>(2));

	// Without the declaration, when the editor asks so.
	Json document;
	document.Set("uri", uri);
	Json position;
	position.Set("line", 3).Set("character", 9);
	Json context;
	context.Set("includeDeclaration", false);
	Json params;
	params.Set("textDocument", document).Set("position", position).Set("context", context);
	CHECK_EQ(session.Request("textDocument/references", params).AsArray().size(), static_cast<size_t>(2));

	// Not on a name: nothing.
	CHECK(session.At("textDocument/references", uri, 4, 1).IsNull());
}

TEST_CASE("LanguageServerRenamesWhatTheCompilerSees")
{
	Session session;
	const std::string uri = "file:///tmp/rename.forge";
	const std::string source =
		"set lives to 3\n"                         // 0
		"function heal(amount)\n"                  // 1
		"\tset total to lives + amount\n"          // 2
		"\tset helper to function(x) return x + amount end\n" // 3
		"\treturn helper(total)\n"                 // 4
		"end\n"
		"function hurt(amount)\n"                  // 6
		"\treturn amount\n"                        // 7
		"end\n"
		"kind Hero\n"                              // 9
		"\tset health to 10\n"                     // 10
		"end\n"
		"say heal(lives)\n";                       // 12
	CHECK(session.Open(uri, source).AsArray().empty());

	// prepareRename names what will change.
	std::string error;
	const Json prepared = RenameAt(session, "textDocument/prepareRename", uri, 2, 23, "", error);
	CHECK_EQ(error, std::string());
	CHECK_EQ(prepared.GetString("placeholder"), std::string("amount"));
	CHECK_EQ(prepared.Get("range").Get("start").Get("character").AsNumber(), 22.0);

	// Only heal's 'amount', including where a function inside it uses it; hurt's stays.
	Json edit = RenameAt(session, "textDocument/rename", uri, 1, 15, "gain", error);
	CHECK_EQ(error, std::string());
	REQUIRE_EQ(EditSpans(edit, uri), (std::vector<std::string> { "1:14-20", "2:22-28", "3:38-44" }));
	CHECK_EQ(edit.Get("changes").Get(uri).AsArray()[0].GetString("newText"), std::string("gain"));

	// A script-level variable and a kind.
	edit = RenameAt(session, "textDocument/rename", uri, 12, 11, "hearts", error);
	CHECK_EQ(error, std::string());
	CHECK_EQ(EditSpans(edit, uri), (std::vector<std::string> { "0:4-9", "2:14-19", "12:9-14" }));
	edit = RenameAt(session, "textDocument/rename", uri, 9, 6, "Champion", error);
	CHECK_EQ(error, std::string());
	CHECK_EQ(EditSpans(edit, uri).size(), static_cast<size_t>(1));

	// Refused, with a reason, instead of a rename that could break the script.
	auto refused = [&](int line, int character, const std::string& newName, const std::string& reason)
	{
		std::string message;
		CHECK(RenameAt(session, "textDocument/rename", uri, line, character, newName, message).IsNull());
		INFO(message);
		CHECK_NE(message.find(reason), std::string::npos);
	};
	refused(10, 6, "hp", "is a field or method");
	refused(12, 1, "speak", "Put the cursor on the name");
	refused(2, 14, "amount", "already means something else");
	refused(2, 6, "lives", "already means something else");
	refused(1, 15, "end", "is a ForgeScript keyword");
	refused(1, 15, "two words", "isn't one name");
	refused(1, 15, "9lives", "isn't");
	refused(1, 15, std::string(256, 'a'), "at most 255 characters");
	CHECK(RenameAt(session, "textDocument/rename", uri, 1, 15, std::string(255, 'a'), error).Get("changes").AsObject().size() == 1);
	refused(1, 15, "print", "is a built-in function");
	refused(1, 15, "find_entity", "is a built-in function");

	// A script with mistakes is not renamed.
	session.Change(uri, source + "set = 4\n", 2);
	refused(1, 15, "gain", "Fix the mistakes");
}

TEST_CASE("LanguageServerLeavesNamesOfOtherScriptsAlone")
{
	TempFolder project("rename");
	project.Write("Game.bproject", "{ \"Name\": \"Game\" }");
	project.Write("Assets/Scripts/Helpers.forge", "function double(n)\n\treturn n * 2\nend\n");
	Session session;
	const std::string helpersUri = LanguageServer::PathToUri(project.Path / "Assets/Scripts/Helpers.forge");
	const std::string mainUri = LanguageServer::PathToUri(project.Path / "Assets/Scripts/Main.forge");
	session.Open(helpersUri, "function double(n)\n\treturn n * 2\nend\n");
	session.Open(mainUri, "use \"Scripts/Helpers\"\nsay double(4)\n");

	std::string error;
	// A name from a used script isn't this script's to rename.
	CHECK(RenameAt(session, "textDocument/rename", mainUri, 1, 5, "twice", error).IsNull());
	CHECK_NE(error.find("isn't made in this script"), std::string::npos);
	// And the script that makes it is used by an open script, which rename wouldn't change.
	CHECK(RenameAt(session, "textDocument/rename", helpersUri, 0, 10, "twice", error).IsNull());
	CHECK_NE(error.find("Main.forge' uses this script"), std::string::npos);
	// Its parameter is its own, so that is fine.
	CHECK_EQ(EditSpans(RenameAt(session, "textDocument/rename", helpersUri, 0, 16, "amount", error), helpersUri),
		(std::vector<std::string> { "0:16-17", "1:8-9" }));
}

TEST_CASE("LanguageServerRenameFindsScriptsThatArentOpen")
{
	TempFolder project("rename-closed");
	project.Write("Game.bproject", "{ \"Name\": \"Game\" }");
	const std::string helpers = "function double(n)\n\treturn n * 2\nend\nfunction half(n)\n\treturn n / 2\nend\n";
	project.Write("Assets/Scripts/Helpers.forge", helpers);
	project.Write("Assets/Scripts/Main.forge", "use \"Scripts/Helpers\"\nsay double(4)\n");
	Session session;
	const std::string helpersUri = LanguageServer::PathToUri(project.Path / "Assets/Scripts/Helpers.forge");
	session.Open(helpersUri, helpers);

	std::string error;
	// Main.forge isn't open, but it uses Helpers and says 'double', so renaming it would break Main.
	CHECK(RenameAt(session, "textDocument/rename", helpersUri, 0, 10, "twice", error).IsNull());
	CHECK_EQ(error, std::string("'Main.forge' uses this script and says 'double' on line 2, and rename only changes this script. "
		"Rename 'double' in both by hand."));
	// Main never says 'half', so 'half' can be renamed.
	CHECK_EQ(EditSpans(RenameAt(session, "textDocument/rename", helpersUri, 3, 10, "halve", error), helpersUri),
		(std::vector<std::string> { "3:9-13" }));

	// A script that reaches Helpers through another one counts too ('use' brings in what the used script uses).
	project.Write("Assets/Scripts/Main.forge", "say 1\n");
	project.Write("Assets/Scripts/Tools.forge", "use \"Scripts/Helpers\"\n");
	project.Write("Assets/Scripts/Level.forge", "use \"Scripts/Tools\"\nsay double(2)\n");
	CHECK(RenameAt(session, "textDocument/rename", helpersUri, 0, 10, "twice", error).IsNull());
	CHECK_EQ(error, std::string("'Level.forge' uses this script through 'Tools.forge' and says 'double' on line 2, and rename only "
		"changes this script. Rename 'double' in both by hand."));

	// Windows and macOS open Helpers.forge for 'use "scripts/helpers"', so a script that writes it in other
	// capitals uses it too (audit S-11).
	project.Write("Assets/Scripts/Level.forge", "use \"scripts/HELPERS\"\nsay double(2)\n");
	CHECK(RenameAt(session, "textDocument/rename", helpersUri, 0, 10, "twice", error).IsNull());
	CHECK_EQ(error, std::string("'Level.forge' uses this script and says 'double' on line 2, and rename only changes this script. "
		"Rename 'double' in both by hand."));

	// Scripts too big to read through in all: rename says so instead of skipping them (audit S-11).
	project.Write("Assets/Scripts/Huge.forge", "use \"Scripts/Helpers\"\n" + std::string(65'000'000, '#') + "\n");
	CHECK(RenameAt(session, "textDocument/rename", helpersUri, 3, 10, "halve", error).IsNull());
	CHECK_NE(error.find("are too big to read through"), std::string::npos);
	std::filesystem::remove(project.Path / "Assets/Scripts/Huge.forge");

	// A field of the same name in another script isn't this name.
	project.Write("Assets/Scripts/Level.forge", "use \"Scripts/Tools\"\nset box to {}\nsay box.double\n");
	CHECK_FALSE(RenameAt(session, "textDocument/rename", helpersUri, 0, 10, "twice", error).IsNull());
}

TEST_CASE("LanguageServerOffersQuickFixes")
{
	Session session;
	const std::string uri = "file:///tmp/fixes.forge";
	auto actionsOn = [&session, &uri](int line)
	{
		Json document;
		document.Set("uri", uri);
		Json position;
		position.Set("line", line).Set("character", 0);
		Json range;
		range.Set("start", position).Set("end", position);
		Json params;
		params.Set("textDocument", document).Set("range", std::move(range)).Set("context", Json(Json::Object()));
		return session.Request("textDocument/codeAction", params);
	};
	auto onlyEdit = [&uri](const Json& action)
	{
		const Json& edits = action.Get("edit").Get("changes").Get(uri);
		REQUIRE_EQ(edits.AsArray().size(), static_cast<size_t>(1));
		return edits.AsArray()[0];
	};

	// 'set x = 5': change '=' to 'to'.
	session.Open(uri, "set x = 5\n");
	Json actions = actionsOn(0);
	REQUIRE_EQ(actions.AsArray().size(), static_cast<size_t>(1));
	const Json& action = actions.AsArray()[0];
	CHECK_EQ(action.GetString("title"), std::string("Change '=' to 'to'"));
	CHECK_EQ(action.GetString("kind"), std::string("quickfix"));
	CHECK_EQ(action.Get("diagnostics").AsArray()[0].GetString("message"), std::string("Use 'to' instead of '=', like: set health to 100"));
	Json edit = onlyEdit(action);
	CHECK_EQ(edit.GetString("newText"), std::string("to"));
	CHECK_EQ(edit.Get("range").Get("start").Get("character").AsNumber(), 6.0);
	CHECK_EQ(edit.Get("range").Get("end").Get("character").AsNumber(), 7.0);
	// Not on other lines.
	session.Change(uri, "say 1\nset x = 5\n", 2);
	CHECK(actionsOn(0).AsArray().empty());
	CHECK_EQ(actionsOn(1).AsArray().size(), static_cast<size_t>(1));

	// A missing 'end' goes after the block's last indented line, at the opener's indent.
	session.Change(uri, "set h to 1\nif h > 0 then\n\tsay \"\u00e9t\u00e9\"\nsay 2\n", 3);
	actions = actionsOn(1);
	REQUIRE_EQ(actions.AsArray().size(), static_cast<size_t>(1));
	edit = onlyEdit(actions.AsArray()[0]);
	CHECK_EQ(edit.GetString("newText"), std::string("\nend"));
	CHECK_EQ(edit.Get("range").Get("start").Get("line").AsNumber(), 2.0);
	// The end of the line in UTF-16 units (10), not bytes (12): a tab, "say ", and "été" in quotes.
	CHECK_EQ(edit.Get("range").Get("start").Get("character").AsNumber(), 10.0);

	// 'x++' becomes 'add 1 to x'.
	session.Change(uri, "set x to 1\nx++\n", 4);
	actions = actionsOn(1);
	REQUIRE_EQ(actions.AsArray().size(), static_cast<size_t>(1));
	CHECK_EQ(onlyEdit(actions.AsArray()[0]).GetString("newText"), std::string("add 1 to x"));

	// A warning's fix too: a name that's never set, close to one that is.
	session.Change(uri, "set health to 1\nsay helth\n", 5);
	actions = actionsOn(1);
	REQUIRE_EQ(actions.AsArray().size(), static_cast<size_t>(1));
	CHECK_EQ(actions.AsArray()[0].GetString("title"), std::string("Change to 'health'"));
	CHECK_EQ(actions.AsArray()[0].Get("diagnostics").AsArray()[0].Get("severity").AsNumber(), 2.0);
	edit = onlyEdit(actions.AsArray()[0]);
	CHECK_EQ(edit.GetString("newText"), std::string("health"));
	CHECK_EQ(edit.Get("range").Get("start").Get("character").AsNumber(), 4.0);
	CHECK_EQ(edit.Get("range").Get("end").Get("character").AsNumber(), 9.0);

	// No mistake, no fixes.
	session.Change(uri, "set x to 1\n", 6);
	CHECK(actionsOn(0).AsArray().empty());
}

TEST_CASE("LanguageServerFormatsADocument")
{
	Session session;
	const std::string uri = "file:///tmp/format.forge";
	session.Open(uri, "if ready then\n  say \"go\"   \nend\n");
	Json document;
	document.Set("uri", uri);
	Json params;
	params.Set("textDocument", document).Set("options", Json(Json::Object()));
	const Json edits = session.Request("textDocument/formatting", params);
	REQUIRE_EQ(edits.AsArray().size(), static_cast<size_t>(1));
	CHECK_EQ(edits.AsArray()[0].GetString("newText"), std::string("if ready then\n\tsay \"go\"\nend\n"));
	CHECK_EQ(edits.AsArray()[0].Get("range").Get("end").Get("line").AsNumber(), 3.0);

	// Already laid out: no edits. Blocks that don't add up: a reason instead.
	session.Change(uri, "if ready then\n\tsay \"go\"\nend\n", 2);
	CHECK(session.Request("textDocument/formatting", params).AsArray().empty());
	session.Change(uri, "if ready then\n", 3);
	const Json refused = session.Request("textDocument/formatting", params);
	CHECK_NE(refused.Get("error").GetString("message").find("missing its 'end'"), std::string::npos);
}

TEST_CASE("FindScriptSymbolsSeesPastElseIf")
{
	const std::vector<LanguageServer::Symbol> symbols = FindScriptSymbols(
		"kind Light\n"
		"\tfunction next(n)\n\t\tif n then\n\t\t\treturn 1\n\t\telse if n then\n\t\t\treturn 2\n\t\tend\n\tend\n"
		"end\n"
		"function after()\nend\n");
	bool found = false;
	for (const LanguageServer::Symbol& symbol : symbols)
	{
		if (symbol.Name == "after")
		{
			found = true;
			CHECK(symbol.Owner.empty());
		}
	}
	CHECK(found);
}

TEST_CASE("FindScriptSymbolsListsDefinitions")
{
	const std::vector<LanguageServer::Symbol> symbols = FindScriptSymbols(
		"use \"helpers\" as h\n"
		"constant MAX is 5\n"
		"kind Door extends Thing\n\tset open to false\n\tfunction toggle()\n\t\tset my open to not my open\n\tend\nend\n"
		"phrase open (door) slowly\n\tsay door\nend\n"
		"for each item in [1]\n\tsay item\nend\n"
		"try\n\tfail \"x\"\ncatch problem\n\tsay problem\nend\n"
		"set broken to (\n");
	std::vector<std::string> described;
	for (const LanguageServer::Symbol& symbol : symbols)
		described.push_back(symbol.Signature + (symbol.Owner.empty() ? "" : " @" + symbol.Owner));
	CHECK_EQ(described, std::vector<std::string> {
		"use \"helpers\" as h @h", "constant MAX is 5", "kind Door extends Thing", "set open to false @Door",
		"function Door.toggle() @Door", "door", "phrase open (door) slowly", "item", "problem", "set broken to (" });
}

TEST_CASE("FindOutlineListsAScriptsDefinitions")
{
	const std::vector<OutlineItem> outline = FindOutline(
		"constant LIMIT is 3\n"                  // 1
		"set speed to 2.5\n"                     // 2
		"function grade(score)\n"                // 3
		"\tset label to \"F\"\n"                 // 4  (inside a function: not listed)
		"\tif score is above 90 then\n"          // 5
		"\t\tset label to \"A\"\n"               // 6
		"\telse if score is above 80 then\n"     // 7
		"\t\tset label to \"B\"\n"               // 8
		"\tend\n"                                // 9
		"\treturn label\n"                       // 10
		"end\n"                                  // 11
		"phrase deal (amount) damage\n"          // 12
		"\tsay amount\n"                         // 13
		"end\n"                                  // 14
		"kind Door extends Thing\n"              // 15
		"\tset open to no\n"                     // 16
		"\tfunction toggle()\n"                  // 17
		"\t\tset my open to not my open\n"       // 18
		"\tend\n"                                // 19
		"end\n"                                  // 20
		"when hit with damage\n"                 // 21
		"\tsay damage\n"                         // 22
		"end\n"                                  // 23
		"set speed to 3\n"                       // 24 (already defined)
		"function unfinished()\n"                // 25
		"\tsay 1\n");                            // 26 (no 'end')

	using Kind = OutlineItem::Kind;
	REQUIRE_EQ(outline.size(), static_cast<size_t>(7));
	CHECK(outline[0].ItemKind == Kind::Constant);
	CHECK_EQ(outline[0].Name, std::string("LIMIT"));
	CHECK(outline[1].ItemKind == Kind::Variable);
	CHECK_EQ(outline[1].Detail, std::string("set speed to 2.5"));

	const OutlineItem& grade = outline[2];
	CHECK(grade.ItemKind == Kind::Function);
	CHECK_EQ(grade.Detail, std::string("function grade(score)"));
	CHECK_EQ(grade.StartLine, 3);
	CHECK_EQ(grade.EndLine, 11); // 'else if' shares its 'if's end
	CHECK_EQ(grade.NameLine, 3);
	CHECK_EQ(grade.NameColumn, 10);
	CHECK_EQ(grade.NameLength, 5);
	CHECK(grade.Children.empty());

	CHECK(outline[3].ItemKind == Kind::Phrase);
	CHECK_EQ(outline[3].Name, std::string("deal (amount) damage"));
	CHECK_EQ(outline[3].EndLine, 14);

	const OutlineItem& door = outline[4];
	CHECK(door.ItemKind == Kind::KindType);
	CHECK_EQ(door.Detail, std::string("kind Door extends Thing"));
	CHECK_EQ(door.StartLine, 15);
	CHECK_EQ(door.EndLine, 20);
	REQUIRE_EQ(door.Children.size(), static_cast<size_t>(2));
	CHECK(door.Children[0].ItemKind == Kind::Variable);
	CHECK_EQ(door.Children[0].Name, std::string("open"));
	CHECK(door.Children[1].ItemKind == Kind::Function);
	CHECK_EQ(door.Children[1].Name, std::string("toggle"));
	CHECK_EQ(door.Children[1].EndLine, 19);

	const OutlineItem& hit = outline[5];
	CHECK(hit.ItemKind == Kind::Handler);
	CHECK_EQ(hit.Name, std::string("when hit with damage"));
	CHECK_EQ(hit.NameColumn, 1);
	CHECK_EQ(hit.NameLength, 20);
	CHECK_EQ(hit.EndLine, 23);

	// A block left open runs to the end of the script.
	CHECK_EQ(outline[6].Name, std::string("unfinished"));
	CHECK_EQ(outline[6].EndLine, 26);

	CHECK(FindOutline("").empty());
	CHECK(FindOutline("end\nend\nfunction (\n").empty());
}

TEST_CASE("OutlineShowsParameterTypes")
{
	const std::vector<OutlineItem> outline = FindOutline("function heal(amount as number, f as function)\n\treturn 1\nend\nsay 2\n");
	REQUIRE_EQ(outline.size(), static_cast<size_t>(1));
	CHECK_EQ(outline[0].Detail, std::string("function heal(amount as number, f as function)"));
	CHECK_EQ(outline[0].EndLine, 3);
}

TEST_CASE("SignaturesShowReturnTypes")
{
	// 'as number' after the ')' (1.7.0) shows in the outline and in hover's signature.
	const std::string source = "function health_left(hp as number) as number\n\treturn hp\nend\nkind Enemy\n\tfunction hp() as number\n\t\treturn 1\n\tend\nend\n";
	const std::vector<OutlineItem> outline = FindOutline(source);
	REQUIRE_FALSE(outline.empty());
	CHECK_EQ(outline[0].Detail, std::string("function health_left(hp as number) as number"));
	bool sawFunction = false;
	bool sawMethod = false;
	for (const LanguageServer::Symbol& symbol : FindScriptSymbols(source))
	{
		if (symbol.Name == "health_left")
		{
			sawFunction = true;
			CHECK_EQ(symbol.Signature, std::string("function health_left(hp as number) as number"));
		}
		if (symbol.Name == "hp" && symbol.Signature.find("function") != std::string::npos)
		{
			sawMethod = true;
			CHECK_EQ(symbol.Signature, std::string("function Enemy.hp() as number"));
		}
	}
	CHECK(sawFunction);
	CHECK(sawMethod);
	// Without one, nothing is added.
	CHECK_EQ(FindOutline("function f(a)\n\treturn a\nend\n")[0].Detail, std::string("function f(a)"));
}

TEST_CASE("SignaturesShowWholeTypes")
{
	// A type of several words ('list of text', 'priority queue', 1.10.0's 'set of Enemy') shows whole,
	// and its words aren't taken for parameters.
	const std::string source = "function f(a as priority queue, b as list of text, c as set of Enemy) as set of text\n\treturn c\nend\n"
		"set visited as set to set_of()\n";
	const std::string signature = "function f(a as priority queue, b as list of text, c as set of Enemy) as set of text";
	const std::vector<OutlineItem> outline = FindOutline(source);
	REQUIRE_EQ(outline.size(), static_cast<size_t>(2));
	CHECK_EQ(outline[0].Detail, signature);
	CHECK(outline[1].ItemKind == OutlineItem::Kind::Variable);
	CHECK_EQ(outline[1].Name, std::string("visited"));
	bool sawFunction = false;
	for (const LanguageServer::Symbol& symbol : FindScriptSymbols(source))
	{
		if (symbol.Name == "f")
		{
			sawFunction = true;
			CHECK_EQ(symbol.Signature, signature);
		}
		CHECK(symbol.Name != "text");
		CHECK(symbol.Name != "queue");
	}
	CHECK(sawFunction);
}

TEST_CASE("OutlineListsTests")
{
	const std::vector<OutlineItem> outline = FindOutline("test \"adds\"\n\texpect 1 + 1 is 2\nend\nset test to 3\n");
	REQUIRE_EQ(outline.size(), static_cast<size_t>(2));
	CHECK(outline[0].ItemKind == OutlineItem::Kind::Handler);
	CHECK_EQ(outline[0].Name, std::string("test \"adds\""));
	CHECK_EQ(outline[0].EndLine, 3);
	CHECK(outline[1].ItemKind == OutlineItem::Kind::Variable);
}

TEST_CASE("OutlineListsSharedValuesInTheirKind")
{
	const std::vector<OutlineItem> outline = FindOutline("kind Enemy\n\tshared count is 0\n\tset health to 5\nend\n");
	REQUIRE_EQ(outline.size(), static_cast<size_t>(1));
	CHECK(outline[0].ItemKind == OutlineItem::Kind::KindType);
	const std::vector<OutlineItem>& members = outline[0].Children;
	REQUIRE_EQ(members.size(), static_cast<size_t>(2));
	CHECK(members[0].ItemKind == OutlineItem::Kind::Variable);
	CHECK_EQ(members[0].Name, std::string("count"));
	CHECK_EQ(members[0].Detail, std::string("shared count is 0"));
	CHECK_EQ(members[1].Name, std::string("health"));
}

TEST_CASE("OutlineShowsAParameterThatCollectsTheRest")
{
	const std::vector<OutlineItem> outline = FindOutline("function total(first, numbers...)\n\treturn 1\nend\n");
	REQUIRE_EQ(outline.size(), static_cast<size_t>(1));
	CHECK_EQ(outline[0].Detail, std::string("function total(first, numbers...)"));
}

TEST_CASE("OutlineListsChoiceSets")
{
	const std::vector<OutlineItem> outline = FindOutline("choices State are idle, running\nset choices to 2\n");
	REQUIRE_EQ(outline.size(), static_cast<size_t>(2));
	CHECK(outline[0].ItemKind == OutlineItem::Kind::Constant);
	CHECK_EQ(outline[0].Name, std::string("State"));
	CHECK_EQ(outline[0].Detail, std::string("choices State are idle, running"));
	CHECK(outline[1].ItemKind == OutlineItem::Kind::Variable);
}

TEST_CASE("LanguageServerGivesAnOutline")
{
	Session session;
	const std::string uri = "file:///tmp/outline.forge";
	session.Open(uri, "set name to \"caf\xC3\xA9\"\nkind Door\n\tset open to no\n\tfunction toggle()\n\tend\n\tproperty shut\n\t\treturn not my open\n\tend\nend\nwhen hit\n\tsay 1\nend\n");
	Json params;
	Json document;
	document.Set("uri", uri);
	params.Set("textDocument", document);
	const Json symbols = session.Request("textDocument/documentSymbol", params);
	REQUIRE_EQ(symbols.AsArray().size(), static_cast<size_t>(3));

	const Json& name = symbols.AsArray()[0];
	CHECK_EQ(name.GetString("name"), std::string("name"));
	CHECK_EQ(name.Get("kind").AsNumber(), 13.0);
	CHECK_EQ(name.Get("selectionRange").Get("start").Get("character").AsNumber(), 4.0);
	CHECK_EQ(name.Get("selectionRange").Get("end").Get("character").AsNumber(), 8.0);
	// The line 'set name to "café"' is 19 bytes but 18 UTF-16 units.
	CHECK_EQ(name.Get("range").Get("end").Get("character").AsNumber(), 18.0);

	const Json& door = symbols.AsArray()[1];
	CHECK_EQ(door.Get("kind").AsNumber(), 5.0);
	CHECK_EQ(door.Get("range").Get("start").Get("line").AsNumber(), 1.0);
	CHECK_EQ(door.Get("range").Get("end").Get("line").AsNumber(), 8.0);
	CHECK_EQ(door.GetString("detail"), std::string("kind Door"));
	const Json::Array& children = door.Get("children").AsArray();
	REQUIRE_EQ(children.size(), static_cast<size_t>(3));
	CHECK_EQ(children[0].Get("kind").AsNumber(), 8.0);  // a field
	CHECK_EQ(children[1].Get("kind").AsNumber(), 6.0);  // a method
	CHECK_EQ(children[2].Get("kind").AsNumber(), 7.0);  // a property
	CHECK_EQ(symbols.AsArray()[2].Get("kind").AsNumber(), 24.0); // an event handler

	Json missing;
	Json other;
	other.Set("uri", "file:///tmp/not-open.forge");
	missing.Set("textDocument", other);
	CHECK(session.Request("textDocument/documentSymbol", missing).IsNull());
}

TEST_CASE("LanguageServerHelpsWithSignatures")
{
	Session session;
	const std::string uri = "file:///tmp/signatures.forge";
	session.Open(uri,
		"function walk(steps, speed)\n"                           // 0
		"end\n"                                                   // 1
		"kind Door\n\tfunction open(force)\n\tend\nend\n"         // 2-5
		"walk(3, \n"                                              // 6
		"save_screenshot(\"a.png\", \n"                          // 7
		"set hero to find_entity(\"Hero\")\n"                     // 8
		"hero.translate(\n"                                       // 9
		"say round(walk(1, 2), \n"                                // 10
		"set d to new Door()\n"                                   // 11
		"d.open(\n"                                               // 12
		"say \"walk(\"\n"                                         // 13
		"walk(1, 2)\n"                                            // 14
		"set name to \"Rex\"\n"                                   // 15
		"say name.split(\n"                                       // 16
		"say [walk(1, [2, 3], \n");                               // 17

	auto at = [&](int line, int character) { return session.At("textDocument/signatureHelp", uri, line, character); };
	auto label = [](const Json& help) { return help.Get("signatures").AsArray().at(0).GetString("label"); };

	// The script's own function, on its second parameter.
	Json help = at(6, 8);
	REQUIRE_FALSE(help.IsNull());
	CHECK_EQ(label(help), std::string("walk(steps, speed)"));
	CHECK_EQ(help.Get("activeParameter").AsNumber(), 1.0);
	const Json::Array& ranges = help.Get("signatures").AsArray()[0].Get("parameters").AsArray();
	REQUIRE_EQ(ranges.size(), static_cast<size_t>(2));
	CHECK_EQ(ranges[1].Get("label").AsArray()[0].AsNumber(), 12.0);
	CHECK_EQ(ranges[1].Get("label").AsArray()[1].AsNumber(), 17.0);

	// An engine function, with ForgeScript type names, on its second parameter.
	help = at(7, 25);
	REQUIRE_FALSE(help.IsNull());
	CHECK_EQ(label(help), std::string("save_screenshot(path: text = \"\", max_width: number = 1920) -> text"));
	CHECK_EQ(help.Get("activeParameter").AsNumber(), 1.0);
	CHECK_EQ(help.Get("signatures").AsArray()[0].Get("parameters").AsArray().size(), static_cast<size_t>(2));
	CHECK_EQ(help.Get("signatures").AsArray()[0].Get("documentation").GetString("value"), std::string("Saves what the player sees."));

	// A method of an engine type the script shows.
	help = at(9, 15);
	REQUIRE_FALSE(help.IsNull());
	CHECK_EQ(label(help), std::string("Entity.translate(offset: vector) -> nothing"));

	// A built-in function around a call that is already closed.
	help = at(10, 22);
	REQUIRE_FALSE(help.IsNull());
	CHECK_EQ(label(help), std::string("round(x, digits)"));
	CHECK_EQ(help.Get("activeParameter").AsNumber(), 1.0);
	// Inside the inner call, the inner function.
	CHECK_EQ(label(at(10, 16)), std::string("walk(steps, speed)"));

	// A kind's function, and a text method.
	CHECK_EQ(label(at(12, 7)), std::string("open(force)"));
	CHECK_EQ(label(at(16, 15)), std::string("text.split(separator)"));

	// Commas inside a list don't count, and the list's call is still found.
	help = at(17, 21);
	REQUIRE_FALSE(help.IsNull());
	CHECK_EQ(label(help), std::string("walk(steps, speed)"));
	CHECK_EQ(help.Get("activeParameter").AsNumber(), 2.0);

	// No help inside text, after a call is closed, or for something unknown.
	CHECK(at(13, 10).IsNull());
	CHECK(at(14, 10).IsNull());
	CHECK(at(1, 2).IsNull());
	CHECK(at(99, 0).IsNull());
}

TEST_CASE("LanguageServerShowsDefaultValues")
{
	// A default value shows in the signature as written, and names inside it aren't parameters.
	const std::vector<LanguageServer::Symbol> symbols = FindScriptSymbols(
		"function attack(target, damage is max(base, 2), label is \"hit {target}\")\nend\n");
	std::vector<std::string> described;
	for (const LanguageServer::Symbol& symbol : symbols)
		described.push_back(symbol.Signature);
	CHECK_EQ(described, std::vector<std::string> {
		"target", "damage", "label", "function attack(target, damage is max(base, 2), label is \"hit {target}\")" });

	Session session;
	const std::string uri = "file:///tmp/defaults.forge";
	session.Open(uri, "function walk(steps, speed is 2)\nend\nwalk(3, \n");
	const Json help = session.At("textDocument/signatureHelp", uri, 2, 8);
	REQUIRE_FALSE(help.IsNull());
	CHECK_EQ(help.Get("signatures").AsArray().at(0).GetString("label"), std::string("walk(steps, speed is 2)"));
	CHECK_EQ(help.Get("activeParameter").AsNumber(), 1.0);

	// A named value is for the parameter with that name, wherever it is in the list.
	session.Open("file:///tmp/named.forge", "function walk(steps, speed is 2, style is \"slow\")\nend\nwalk(3, style: \n");
	const Json named = session.At("textDocument/signatureHelp", "file:///tmp/named.forge", 2, 15);
	REQUIRE_FALSE(named.IsNull());
	CHECK_EQ(named.Get("activeParameter").AsNumber(), 2.0);
}

TEST_CASE("LanguageServerKnowsNamesSetByTakingApart")
{
	const std::vector<LanguageServer::Symbol> symbols = FindScriptSymbols("set name, score to [\"Ron\", 9]\nsay name\n");
	std::vector<std::string> names;
	for (const LanguageServer::Symbol& symbol : symbols)
		names.push_back(symbol.Name);
	CHECK_EQ(names, std::vector<std::string> { "name", "score" });
}

TEST_CASE("LanguageServerPairsAMatchWithItsEnd")
{
	// The match's 'end' must not close the function, or 'after' would look like it's inside it.
	const std::vector<OutlineItem> outline = FindOutline(
		"function sound(weapon)\n"
		"\tmatch weapon\n"
		"\tis \"sword\" then return \"slash\"\n"
		"\totherwise return \"thud\"\n"
		"\tend\n"
		"end\n"
		"function after()\n"
		"end\n");
	REQUIRE(outline.size() == 2);
	CHECK(outline[0].Name == "sound");
	CHECK(outline[0].EndLine == 6);
	CHECK(outline[1].Name == "after");
}

TEST_CASE("LanguageServerPublishesWarnings")
{
	TempFolder folder("warnings");
	Session session;
	const std::string uri = LanguageServer::PathToUri(folder.Path / "menu.forge");

	// An engine function hidden by a value, and an engine phrase hidden by brackets (test-api.json).
	Json diagnostics = session.Open(uri, "set find_entity to 1\nsay find_entity(\"Menu\")\nhide (find_entity)\n");
	REQUIRE_EQ(diagnostics.AsArray().size(), static_cast<size_t>(2));
	const Json& hidden = diagnostics.AsArray()[0];
	CHECK_EQ(hidden.Get("severity").AsNumber(), 2.0);
	CHECK_EQ(RangeValue(hidden, "start", "line"), 0);
	CHECK_EQ(RangeValue(hidden, "start", "character"), 4);
	CHECK_EQ(RangeValue(hidden, "end", "character"), 15);
	const Json& brackets = diagnostics.AsArray()[1];
	CHECK_EQ(brackets.Get("severity").AsNumber(), 2.0);
	CHECK_EQ(RangeValue(brackets, "start", "line"), 2);
	CHECK_CONTAINS(brackets.GetString("message"), "like: hide find_entity");

	// While the script has a mistake, only the mistake shows.
	diagnostics = session.Change(uri, "set find_entity to 1\nsay find_entity(\"Menu\")\nset to 5\n", 2);
	REQUIRE_EQ(diagnostics.AsArray().size(), static_cast<size_t>(1));
	CHECK_EQ(diagnostics.AsArray()[0].Get("severity").AsNumber(), 1.0);
}

TEST_CASE("LanguageServerStrictSendsWarningsAsMistakes")
{
	// initializationOptions.strict, as 'forgescript --check --strict': the same warnings, shown as mistakes.
	TempFolder folder("strict");
	Session session(c_TestApi, true);
	const std::string uri = LanguageServer::PathToUri(folder.Path / "menu.forge");
	const Json diagnostics = session.Open(uri, "set find_entity to 1\nsay find_entity(\"Menu\")\n");
	REQUIRE_EQ(diagnostics.AsArray().size(), static_cast<size_t>(1));
	CHECK_EQ(diagnostics.AsArray()[0].Get("severity").AsNumber(), 1.0);
	CHECK_CONTAINS(diagnostics.AsArray()[0].GetString("message"), "hides the built-in function 'find_entity'");
}

TEST_CASE("LanguageServerSurvivesDeepNesting")
{
	// Audit S-1: a hostile file must give a diagnostic, not take the server (and Chisel's checks) down.
	TempFolder folder("deep");
	Session session;
	const std::string uri = LanguageServer::PathToUri(folder.Path / "deep.forge");
	const std::string source = "set x to " + std::string(100000, '[') + "1" + std::string(100000, ']') + "\n";
	const Json diagnostics = session.Open(uri, source);
	REQUIRE_EQ(diagnostics.AsArray().size(), static_cast<size_t>(1));
	CHECK_CONTAINS(diagnostics.AsArray()[0].GetString("message"), "nested too deeply");
}

TEST_CASE("LanguageServerKeepsUseInsideTheProject")
{
	TempFolder project("inside");
	project.Write("Game.bproject", "{ \"Name\": \"Game\", \"AssetDirectory\": \"Content\" }");
	project.Write("Secret.forge", "set secret to 42\n");
	project.Write("Content/Scripts/Main.forge", "");
	const std::filesystem::path content = project.Path / "Content";
	CHECK(ResolveUsePath(content, "../Secret").empty());
	CHECK(ResolveUsePath(content, (project.Path / "Secret").generic_string()).empty());
	CHECK_FALSE(ResolveUsePath(content, "Scripts/Main").empty());

	Session session;
	const std::string uri = LanguageServer::PathToUri(project.Path / "Content/Scripts/Main.forge");
	const Json diagnostics = session.Open(uri, "use \"../Secret\"\n");
	REQUIRE_EQ(diagnostics.AsArray().size(), static_cast<size_t>(1));
	CHECK_CONTAINS(diagnostics.AsArray()[0].GetString("message"), "'use' only reaches scripts inside");

	// A link inside the assets that points outside them is not followed.
	std::error_code error;
	std::filesystem::create_symlink(project.Path / "Secret.forge", content / "Linked.forge", error);
	if (!error)
	{
		CHECK(ResolveUsePath(content, "Linked").empty());
		const Json linked = session.Change(uri, "use \"Linked\"\n", 2);
		REQUIRE_EQ(linked.AsArray().size(), static_cast<size_t>(1));
		CHECK_EQ(linked.AsArray()[0].GetString("message"), std::string("Could not find the script \"Linked\" to use."));
	}
}

TEST_CASE("OutlineListsContractsWithTheirNeeds")
{
	const std::string source = "contract Damageable\n\tneeds health\n\tneeds take_hit(amount)\nend\nkind Crate follows Damageable\n\tset health to 1\nend\n";
	const std::vector<OutlineItem> outline = FindOutline(source);
	REQUIRE_EQ(outline.size(), static_cast<size_t>(2));
	CHECK(outline[0].ItemKind == OutlineItem::Kind::Contract);
	CHECK_EQ(outline[0].Name, std::string("Damageable"));
	CHECK_EQ(outline[0].EndLine, 4);
	REQUIRE_EQ(outline[0].Children.size(), static_cast<size_t>(2));
	CHECK(outline[0].Children[0].ItemKind == OutlineItem::Kind::Variable);
	CHECK(outline[0].Children[1].ItemKind == OutlineItem::Kind::Function);
	CHECK_EQ(outline[0].Children[1].Detail, std::string("needs take_hit(amount)"));
	CHECK(outline[1].ItemKind == OutlineItem::Kind::KindType);
	CHECK_EQ(outline[1].Children.size(), static_cast<size_t>(1));
}

TEST_CASE("OutlineAndSymbolsListPropertiesInTheirKind")
{
	// A property is a member of its kind, like a field, and its block's lines aren't listed.
	const std::string source = "kind Player\n\tset health to 5\n\tkeep my health between 0 and 10\n\tproperty percent as number\n\t\tset x to 1\n"
		"\t\treturn my health * 10\n\tend\n\twhen my health is set to amount\n\t\tset my health to amount\n\tend\nend\nset property to 2\n";
	const std::vector<OutlineItem> outline = FindOutline(source);
	REQUIRE_EQ(outline.size(), static_cast<size_t>(2));
	REQUIRE_EQ(outline[0].Children.size(), static_cast<size_t>(3));
	CHECK_EQ(outline[0].Children[1].Name, std::string("percent"));
	CHECK(outline[0].Children[1].ItemKind == OutlineItem::Kind::Property);
	CHECK(outline[0].Children[0].ItemKind == OutlineItem::Kind::Variable);
	CHECK_EQ(outline[0].Children[1].Detail, std::string("property percent as number"));
	CHECK_EQ(outline[0].Children[1].StartLine, 4);
	CHECK_EQ(outline[0].Children[1].EndLine, 7);
	CHECK_EQ(outline[0].Children[2].Name, std::string("when my health is set to amount"));
	CHECK_EQ(outline[0].EndLine, 11);
	CHECK_EQ(outline[1].Name, std::string("property"));
	bool sawProperty = false;
	for (const LanguageServer::Symbol& symbol : FindScriptSymbols(source))
	{
		if (symbol.Name == "percent")
		{
			sawProperty = true;
			CHECK_EQ(symbol.Owner, std::string("Player"));
			CHECK_EQ(symbol.Signature, std::string("property Player.percent as number"));
		}
	}
	CHECK(sawProperty);
}

TEST_CASE("OutlineAndHoverShowTypesOnVariablesAndFields")
{
	// A typed 'set' or 'shared' line defines its name like an untyped one, and shows its type.
	const std::string source = "set names as list of text to [\"a\"]\nkind Ship\n\tset fuel as number to 5\n\tshared count as number is 0\nend\nsay names\n";
	const std::vector<OutlineItem> outline = FindOutline(source);
	REQUIRE_EQ(outline.size(), static_cast<size_t>(2));
	CHECK(outline[0].ItemKind == OutlineItem::Kind::Variable);
	CHECK_EQ(outline[0].Detail, std::string("set names as list of text to [ \"a\" ]"));
	REQUIRE_EQ(outline[1].Children.size(), static_cast<size_t>(2));
	CHECK_EQ(outline[1].Children[0].Detail, std::string("set fuel as number to 5"));
	CHECK_EQ(outline[1].Children[1].Name, std::string("count"));

	Session session;
	const std::string uri = "file:///tmp/typed.forge";
	session.Open(uri, source);
	CHECK(HoverText(session.At("textDocument/hover", uri, 5, 5)).find("set names as list of text to") != std::string::npos);
}

TEST_CASE("WarnsWhenNothingInTheProjectListensForAnEvent")
{
	// A Bellows project: every script in its asset folder hears every event, Python's too.
	TempFolder folder("events");
	folder.Write("Game.bproject", "{ \"Name\": \"Game\" }");
	folder.Write("Assets/Scripts/door.forge", "when door opened\n\tsay 1\nend\nwhen \"Start\" is clicked\nend\nwait for \"level done\"\n");
	folder.Write("Assets/Scripts/boss.py", "def on_event(self, name, *values):\n    if name == 'boss died':  # 'only a comment'\n        pass\n");
	const std::filesystem::path main = folder.Path / "Assets/Scripts/main.forge";
	const std::string text = "trigger door opened\ntrigger clicked\ntrigger level done\ntrigger boss died\n"
		"trigger door opend\ntrigger Door Opened\ntrigger \"only a comment\"\ntrigger with_nobody\n";
	folder.Write("Assets/Scripts/main.forge", text);

	const LanguageServer server(LanguageServer::Options {});
	std::vector<CompileError> found = server.FindWarningsIn(main, text);
	REQUIRE_EQ(found.size(), static_cast<size_t>(4));
	CHECK_EQ(found[0].Line, 5);
	CHECK_EQ(found[0].Column, 9);
	CHECK_EQ(found[0].Message, std::string("Nothing listens for 'door opend'. No script in this project has 'when door opend' or 'wait for door opend'. "
		"Did you mean 'door opened'?"));
	// The quick fix keeps the words as words.
	CHECK_EQ(found[0].FixTitle, std::string("Change to 'door opened'"));
	CHECK_EQ(found[0].FixColumn, 9);
	CHECK_EQ(found[0].FixEndColumn, 19);
	CHECK_EQ(found[0].FixText, std::string("door opened"));
	// Letters must match exactly, so a case slip is caught too.
	CHECK_CONTAINS(found[1].Message, "Nothing listens for 'Door Opened'.");
	CHECK_CONTAINS(found[1].Message, "Did you mean 'door opened'?");
	// Quoted text in a Python comment isn't a listener, and Python's texts are never suggested.
	CHECK_CONTAINS(found[2].Message, "Nothing listens for 'only a comment'.");
	CHECK_EQ(found[3].Message.find("Did you mean"), std::string::npos);

	// An open script's unsaved text counts instead of its file.
	Session session(false);
	session.Open(LanguageServer::PathToUri(folder.Path / "Assets/Scripts/door.forge"), "when door opend\nend\n");
	found = session.Server.FindWarningsIn(main, "trigger door opend\ntrigger door opened\n");
	REQUIRE_EQ(found.size(), static_cast<size_t>(1));
	CHECK_EQ(found[0].Line, 2);

	// Fixing the listener in its tab sends the triggering tab's diagnostics again, now with no warning.
	const std::string mainUri = LanguageServer::PathToUri(main);
	session.Open(mainUri, "trigger door opened\n");
	session.Change(LanguageServer::PathToUri(folder.Path / "Assets/Scripts/door.forge"), "when door opened\nend\n", 2);
	REQUIRE_EQ(session.Dependents.size(), static_cast<size_t>(1));
	CHECK_EQ(session.Dependents[0].Get("params").GetString("uri"), mainUri);
	CHECK(session.Dependents[0].Get("params").Get("diagnostics").AsArray().empty());

	// A name that can't be written as words is suggested in quotes.
	folder.Write("Assets/Scripts/hatch.forge", "when \"hatch-open\"\nend\n");
	found = server.FindWarningsIn(main, "trigger hatch open\n");
	REQUIRE_EQ(found.size(), static_cast<size_t>(1));
	CHECK_EQ(found[0].FixText, std::string("\"hatch-open\""));
}

TEST_CASE("WorkerMessagesCountAsSentAndHeardEvents")
{
	// 'tell planner new day' sends 'new day' to the worker's 'when new day'; its 'reply plans ready' is
	// heard by 'when planner says plans ready' (1.10.0). Neither side is "nothing listens" or a typo.
	TempFolder folder("workers");
	folder.Write("Game.bproject", "{ \"Name\": \"Game\" }");
	const std::filesystem::path main = folder.Path / "Assets/Scripts/mayor.forge";
	const std::filesystem::path worker = folder.Path / "Assets/Scripts/planner.forge";
	const std::string mainText = "set planner to start worker \"Scripts/planner.forge\"\ntell planner new day with 7\n"
		"when planner says plans ready with plans\nend\ntell planner new dya\n";
	const std::string workerText = "when new day with hour\n\treply plans ready with []\nend\nreply plans redy\n";
	folder.Write("Assets/Scripts/mayor.forge", mainText);
	folder.Write("Assets/Scripts/planner.forge", workerText);

	const ScriptEvents events = FindScriptEvents(mainText);
	REQUIRE_EQ(events.Listeners.size(), static_cast<size_t>(1));
	CHECK_EQ(events.Listeners[0].Name, std::string("plans ready"));
	CHECK_EQ(events.Listeners[0].ValueNames, std::vector<std::string> { "plans" });
	REQUIRE_EQ(events.Triggers.size(), static_cast<size_t>(2));
	CHECK_EQ(events.Triggers[0].Name, std::string("new day"));
	CHECK_EQ(events.Triggers[0].Column, 14);

	const LanguageServer server(LanguageServer::Options {});
	std::vector<CompileError> found = server.FindWarningsIn(main, mainText);
	REQUIRE_EQ(found.size(), static_cast<size_t>(1));
	CHECK_EQ(found[0].Line, 5);
	CHECK_CONTAINS(found[0].Message, "Nothing listens for 'new dya'.");
	CHECK_CONTAINS(found[0].Message, "Did you mean 'new day'?");
	found = server.FindWarningsIn(worker, workerText);
	REQUIRE_EQ(found.size(), static_cast<size_t>(1));
	CHECK_EQ(found[0].Line, 4);
	CHECK_CONTAINS(found[0].Message, "Nothing listens for 'plans redy'.");

	// Without a worker started into the name, 'when bob says hi' is the event "bob says hi", as before.
	CHECK_EQ(FindScriptEvents("when bob says hi\nend\n").Listeners[0].Name, std::string("bob says hi"));
}

TEST_CASE("LanguageServerDoesNotOfferAnotherScriptsUnderscoreNames")
{
	TempFolder folder("private-names");
	folder.Write("helpers.forge", "set _cache to [1]\nset count to 2\nfunction _helper()\n\treturn 3\nend\nfunction greet()\n\treturn 4\nend\n");
	Session session;
	const std::string uri = LanguageServer::PathToUri(folder.Path / "main.forge");
	session.Open(uri, "use \"helpers\" as h\nsay h.\nuse \"helpers\"\nsay \n");
	const std::vector<std::string> members = Labels(session.At("textDocument/completion", uri, 1, 6));
	CHECK(Has(members, "count"));
	CHECK(Has(members, "greet"));
	CHECK_FALSE(Has(members, "_cache"));
	CHECK_FALSE(Has(members, "_helper"));
	const std::vector<std::string> names = Labels(session.At("textDocument/completion", uri, 3, 4));
	CHECK(Has(names, "greet"));
	CHECK_FALSE(Has(names, "_helper"));
}

TEST_CASE("EventWarningsOutsideAProjectAndWhereTheyCantBeSure")
{
	// Not in a project: 'forgescript' runs a script and the ones it uses, so only they can hear it.
	TempFolder folder("events-plain");
	folder.Write("helper.forge", "when ping\nend\n");
	folder.Write("other.forge", "when pong\nend\n");
	const std::string text = "use \"helper\"\ntrigger ping\ntrigger pong\n";
	folder.Write("main.forge", text);
	const LanguageServer server(LanguageServer::Options {});
	std::vector<CompileError> found = server.FindWarningsIn(folder.Path / "main.forge", text);
	REQUIRE_EQ(found.size(), static_cast<size_t>(1));
	CHECK_EQ(found[0].Message, std::string("Nothing listens for 'pong'. This script and the scripts it uses have no 'when pong' or 'wait for pong'. "
		"Did you mean 'ping'?"));
	// The script's own handlers and 'wait for' count.
	CHECK(server.FindWarningsIn(folder.Path / "main.forge", "when tick\nend\ntrigger tick\nwait for tock\ntrigger tock\n").empty());
	// No place, no warning: an unsaved script, or a path that isn't a file.
	CHECK(server.FindWarningsIn(std::filesystem::path(), "trigger zzz\n").empty());
	CHECK(server.FindWarningsIn(folder.Path / "never-saved.forge", "trigger zzz\n").empty());
	// A field handler inside a kind isn't an event someone triggers.
	CHECK_EQ(server.FindWarningsIn(folder.Path / "main.forge", "kind Door\n\tset open to false\n\twhen my open changes\n\tend\nend\ntrigger my open changes\n").size(),
		static_cast<size_t>(1));
}

TEST_CASE("CheckersWarnAboutValueNamesFromTheApiDescription")
{
	// forgescript --check and the language server read engine functions' and constructors' value names
	// from the API description, and warn about a name a call gives that the function doesn't have.
	TempFolder folder("engine-value-names");
	folder.Write("api.json", "{ \"functions\": [ { \"name\": \"raycast\", \"params\": [ { \"name\": \"origin\" }, { \"name\": \"direction\" }, "
		"{ \"name\": \"max_distance\", \"default\": 1000 }, { \"name\": \"ignore\", \"default\": null } ] } ], "
		"\"types\": [ { \"name\": \"Material\", \"members\": [], \"constructor\": { \"params\": [ { \"name\": \"name\" }, "
		"{ \"name\": \"roughness\" } ] } } ], \"phrases\": [] }");
	LanguageServer server(LanguageServer::Options { folder.Path / "api.json" });
	const std::vector<CompileError> warnings = server.FindWarningsIn(folder.Path / "Jump.forge",
		"set hit to raycast(vector(0, 1, 0), vector(0, -1, 0), ignore: nothing)\n"
		"set miss to raycast(vector(0, 1, 0), vector(0, -1, 0), ignor: nothing)\n"
		"set gold to Material(\"Gold\", roughnes: 0.2)\n");
	REQUIRE(warnings.size() == 2);
	CHECK_EQ(warnings[0].Line, 2);
	CHECK_EQ(warnings[0].Message, std::string("'raycast' has no value called 'ignor'. Did you mean 'ignore'?"));
	CHECK_EQ(warnings[1].Line, 3);
	CHECK_EQ(warnings[1].Message, std::string("'Material' has no value called 'roughnes'. Did you mean 'roughness'?"));
}

namespace {

	// An engine API that sends three events and names animation events in two kinds of file, as
	// forgescript-api.json does.
	const char* c_EventsApi = R"({ "version": 1, "functions": [], "types": [], "phrases": [],
		"events": [
			{ "name": "collided", "values": [ { "name": "other", "type": "Entity" } ], "doc": "Sent when the entity starts touching another body" },
			{ "name": "animation finished", "values": [ { "name": "entity", "type": "Entity" }, { "name": "clip", "type": "str" } ], "doc": "Sent when a clip ends" },
			{ "name": "created", "values": [], "doc": "Sent once, when the scene starts" } ],
		"event_files": [
			{ "extension": ".bimport", "names": "Clips/*/Events/*/Name", "values": [ { "name": "entity", "type": "Entity" }, { "name": "clip", "type": "str" } ],
			  "doc": "an event on a model's clip" },
			{ "extension": ".bspriteframes", "names": "Clips/*/Frames/*/Event", "values": [ { "name": "entity", "type": "Entity" }, { "name": "clip", "type": "str" } ],
			  "doc": "an event on a sprite's frame" },
			{ "extension": ".forge", "names": "x", "values": [], "doc": "not usable: scripts are read as scripts" } ] })";

	// A project whose scripts, models and sprites send and hear events.
	void WriteEventsProject(const TempFolder& folder)
	{
		folder.Write("api.json", c_EventsApi);
		folder.Write("Game.bproject", "{ \"Name\": \"Game\" }");
		folder.Write("Assets/Models/hero.glb.bimport", R"({ "Front": "-Z", "Clips": { "Walk": { "Events": [ { "Time": 0.25, "Name": "footstep" } ] } } })");
		folder.Write("Assets/Sprites/gem.bspriteframes", R"({ "Clips": [ { "Name": "Spin", "Frames": [ { "Cell": 0 }, { "Cell": 1, "Event": "sparkle" } ] } ] })");
		folder.Write("Assets/Sprites/broken.bspriteframes", "{ not json");
		folder.Write("Assets/Scripts/door.forge", "trigger door opened with 1, 2, 3\n");
		folder.Write("Assets/Scripts/boss.py", "bellows.emit('boss died')\n");
	}

}

TEST_CASE("WarnsWhenAWhenNamesAnEventNothingSends")
{
	TempFolder folder("sent-events");
	WriteEventsProject(folder);
	const std::filesystem::path main = folder.Path / "Assets/Scripts/main.forge";
	const std::string text =
		"when colided with other\nend\n"                            // 1: the engine's 'collided', misspelled
		"when sparkel with who, clip\nend\n"                        // 3: the sprite's 'sparkle'
		"when footstep with who, clip\nend\n"                       // 5: the model's event: fine
		"when door opend\nend\n"                                    // 7: a script's 'door opened'
		"when door opened with a, b, c\nend\n"                      // 9: scripts may send any values
		"when boss died\nend\n"                                     // 11: Python sends it
		"when my own quiet thing\nend\n"                            // 13: no close name: maybe sent some other way
		"when animation finished with who, clip, extra, more\nend\n" // 15: two names too many
		"when created with x\nend\n"                                // 17: sends no values
		"when \"Start\" is collided with other\nend\n"              // 19: the entity form is fine
		"when \"colided\"\nend\n"                                   // 21: quoted, so the fix is quoted
		"wait for animation finshed\n"                              // 23
		"when Collided with other\nend\n";                          // 24: letters must match exactly
	folder.Write("Assets/Scripts/main.forge", text);

	const LanguageServer server(LanguageServer::Options { folder.Path / "api.json" });
	const std::vector<CompileError> found = server.FindWarningsIn(main, text);
	REQUIRE_EQ(found.size(), static_cast<size_t>(8));
	CHECK_EQ(found[0].Line, 1);
	CHECK_EQ(found[0].Column, 6);
	CHECK_EQ(found[0].Message, std::string("Nothing sends 'colided', so this 'when' never runs: it isn't one of the engine's events, "
		"an animation event in this project or a 'trigger' in its scripts. Did you mean 'collided'?"));
	CHECK_EQ(found[0].FixTitle, std::string("Change to 'collided'"));
	CHECK_EQ(found[0].FixColumn, 6);
	CHECK_EQ(found[0].FixEndColumn, 13);
	CHECK_EQ(found[0].FixText, std::string("collided"));
	CHECK_EQ(found[1].Line, 3);
	CHECK_CONTAINS(found[1].Message, "Did you mean 'sparkle'?");
	CHECK_EQ(found[2].Line, 7);
	CHECK_CONTAINS(found[2].Message, "Did you mean 'door opened'?");
	CHECK_EQ(found[3].Line, 15);
	CHECK_EQ(found[3].Column, 41);
	CHECK_EQ(found[3].Message, std::string("'animation finished' sends 2 values (entity and clip), so 'extra' and the names after it are always nothing."));
	CHECK_EQ(found[4].Line, 17);
	CHECK_EQ(found[4].Message, std::string("'created' sends no values, so 'x' is always nothing."));
	CHECK_EQ(found[5].Line, 21);
	CHECK_EQ(found[5].FixText, std::string("\"collided\""));
	CHECK_EQ(found[6].Line, 23);
	CHECK_CONTAINS(found[6].Message, "so this 'wait for' waits forever");
	CHECK_CONTAINS(found[6].Message, "Did you mean 'animation finished'?");
	CHECK_EQ(found[7].Line, 24);
	CHECK_CONTAINS(found[7].Message, "Did you mean 'collided'?");

	// An animation event's values are judged too.
	const std::string extra = "when footstep with who, clip, extra\nend\n";
	const std::vector<CompileError> animation = server.FindWarningsIn(main, extra);
	REQUIRE_EQ(animation.size(), static_cast<size_t>(1));
	CHECK_EQ(animation[0].Message, std::string("The animation event 'footstep' sends 2 values (entity and clip), so 'extra' is always nothing."));

	// Without the engine's events, or outside a project, nothing can be sure what's sent: no warning.
	const LanguageServer withoutApi(LanguageServer::Options {});
	CHECK(withoutApi.FindWarningsIn(main, "when colided with other\nend\n").empty());
	TempFolder loose("loose-events");
	loose.Write("main.forge", "when colided with other\nend\n");
	CHECK(server.FindWarningsIn(loose.Path / "main.forge", "when colided with other\nend\n").empty());
}

TEST_CASE("CompletionOffersEventNamesAfterWhen")
{
	TempFolder folder("complete-events");
	WriteEventsProject(folder);
	Session session(folder.Path / "api.json");
	const std::string uri = LanguageServer::PathToUri(folder.Path / "Assets/Scripts/main.forge");
	session.Open(uri, "when animation fi\nwhen \"Start\" is \nwait for \nwhen door opened with \nwhen my health \nset x to 1\n");

	const Json items = session.At("textDocument/completion", uri, 0, 17);
	const std::vector<std::string> labels = Labels(items);
	for (const char* name : { "collided", "animation finished", "created", "footstep", "sparkle", "door opened" })
		CHECK(Has(labels, name));
	// A name of several words replaces everything written after 'when'.
	for (const Json& item : items.AsArray())
	{
		if (item.GetString("label") != "animation finished")
			continue;
		CHECK_EQ(item.GetString("detail"), std::string("engine event with entity, clip"));
		const Json& edit = item.Get("textEdit");
		CHECK_EQ(edit.GetString("newText"), std::string("animation finished"));
		CHECK_EQ(edit.Get("range").Get("start").Get("character").AsNumber(), 5.0);
		CHECK_EQ(edit.Get("range").Get("end").Get("character").AsNumber(), 17.0);
	}
	CHECK(Has(Labels(session.At("textDocument/completion", uri, 1, 16)), "collided"));
	CHECK(Has(Labels(session.At("textDocument/completion", uri, 2, 9)), "footstep"));
	// Past 'with', in a field handler, and elsewhere, the usual completion.
	CHECK_FALSE(Has(Labels(session.At("textDocument/completion", uri, 3, 22)), "collided"));
	CHECK_FALSE(Has(Labels(session.At("textDocument/completion", uri, 4, 15)), "collided"));
	CHECK_FALSE(Has(Labels(session.At("textDocument/completion", uri, 5, 9)), "collided"));
}

TEST_CASE("HoverOnAnEventShowsWhatSendsIt")
{
	TempFolder folder("hover-events");
	WriteEventsProject(folder);
	Session session(folder.Path / "api.json");
	const std::string uri = LanguageServer::PathToUri(folder.Path / "Assets/Scripts/main.forge");
	session.Open(uri, "when animation finished with who, clip\nend\nwhen sparkle\nend\nwhen door opened\nend\nwhen nobody sends this\nend\n");

	const std::string engine = HoverText(session.At("textDocument/hover", uri, 0, 8));
	CHECK_CONTAINS(engine, "when animation finished with entity, clip");
	CHECK_CONTAINS(engine, "An engine event. Sent when a clip ends.");
	CHECK_CONTAINS(HoverText(session.At("textDocument/hover", uri, 2, 6)), "An animation event: sent for an event on a sprite's frame (.bspriteframes).");
	CHECK_CONTAINS(HoverText(session.At("textDocument/hover", uri, 4, 6)), "An event the game's scripts send with 'trigger door opened'.");
	// An event nothing is known to send gets the usual hover for its words (none here).
	CHECK(HoverText(session.At("textDocument/hover", uri, 6, 6)).find("event") == std::string::npos);

	// The hover covers the event's whole name, on an indented line too.
	session.Open(uri, "function f()\n\twait for animation finished\nend\n");
	const Json waited = session.At("textDocument/hover", uri, 1, 22);
	CHECK_CONTAINS(HoverText(waited), "wait for animation finished with entity, clip");
	CHECK(RangeValue(waited, "start", "character") == 10);
	CHECK(RangeValue(waited, "end", "character") == 28);
}

// 1.11.0 (Dec 16 2026): the outline's handler runs to its own 'end', not to an 'end' in its event's name.
TEST_CASE("OutlineReadsEndInAnEventNameAsAWord")
{
	const std::vector<OutlineItem> outline = FindOutline("when path end with who\n\tsay who\nend\nfunction later()\nend\n");
	REQUIRE_EQ(outline.size(), static_cast<size_t>(2));
	CHECK(outline[0].ItemKind == OutlineItem::Kind::Handler);
	CHECK_EQ(outline[0].EndLine, 3);
	CHECK(outline[1].ItemKind == OutlineItem::Kind::Function);
	CHECK_EQ(outline[1].StartLine, 4);
}

// 2.0.2 (Jan 1 2027): the outline's function runs to its own 'end', not to a value named 'end' in a call.
TEST_CASE("OutlineReadsEndBeforeAColonAsAName")
{
	const std::vector<OutlineItem> outline = FindOutline("function go(a, b)\n\treturn find_path(start: a, end: b)\nend\nfunction later()\nend\n");
	REQUIRE_EQ(outline.size(), static_cast<size_t>(2));
	CHECK_EQ(outline[0].EndLine, 3);
	CHECK_EQ(outline[1].StartLine, 4);
}

// 2.0.2 (Jan 1 2027): hover on a keyword used as a value's name ('parent:') doesn't explain the keyword.
TEST_CASE("HoverLeavesAKeywordNameAlone")
{
	Session session;
	const std::string uri = "file:///tmp/keyword-names.forge";
	session.Open(uri, "set sword to create_entity(\"Sword\", parent: self)\nif true then\n\tsay 1\nend\n");
	CHECK(HoverText(session.At("textDocument/hover", uri, 0, 38)).empty());
	// Elsewhere the keyword keeps its help.
	CHECK_FALSE(HoverText(session.At("textDocument/hover", uri, 1, 1)).empty());
}
