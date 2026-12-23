#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Audio/AudioEngine.h"
#include "Bellows/Core/Log.h"
#include "Bellows/Scripting/ScriptEngine.h"
#include "ShaderCompiler.h"

namespace {

	// After each test case, the GPU memory its resources held is freed, as a frame would free it.
	struct GpuGarbageListener : doctest::IReporter
	{
		explicit GpuGarbageListener(const doctest::ContextOptions&) {}
		void report_query(const doctest::QueryData&) override {}
		void test_run_start() override {}
		void test_run_end(const doctest::TestRunStats&) override {}
		void test_case_start(const doctest::TestCaseData&) override {}
		void test_case_reenter(const doctest::TestCaseData&) override {}
		void test_case_end(const doctest::CurrentTestCaseStats&) override { BellowsTests::CollectGpuGarbage(); }
		void test_case_exception(const doctest::TestCaseException&) override {}
		void subcase_start(const doctest::SubcaseSignature&) override {}
		void subcase_end() override {}
		void log_assert(const doctest::AssertData&) override {}
		void log_message(const doctest::MessageData&) override {}
		void test_case_skipped(const doctest::TestCaseData&) override {}
	};

	REGISTER_LISTENER("gpu-garbage", 1, GpuGarbageListener);

}

int main(int argc, char** argv)
{
	Bellows::Log::Specification logSpecification;
	logSpecification.EnableConsole = std::getenv("BELLOWS_TEST_VERBOSE") != nullptr;
	logSpecification.LogFilePath = "BellowsTests.log";
	Bellows::Log::Init(logSpecification);
	Bellows::Log::SetBreakOnAssert(false);

	// Custom shaders compile as they do in the editor.
	Bellows::ShaderCompiler::Register();

	// Audio (silent null device) and Python live for the whole run; the shared GPU application reuses them.
	Bellows::AudioEngine::Init(true);
	if (!Bellows::ScriptEngine::Init())
	{
		fprintf(stderr, "Failed to start Python; see BellowsTests.log\n");
		return 1;
	}

	doctest::Context context;
	context.applyCommandLine(argc, argv);
	const int result = context.run();

	BellowsTests::ShutdownTestApplication();
	Bellows::ScriptEngine::Shutdown();
	Bellows::AudioEngine::Shutdown();
	Bellows::Log::Shutdown();
	return result;
}
