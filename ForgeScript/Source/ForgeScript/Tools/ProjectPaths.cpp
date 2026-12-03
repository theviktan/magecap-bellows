#include "ForgeScript/Tools/ProjectPaths.h"

#include "ForgeScript/Compiler/Compiler.h"
#include "ForgeScript/Core/Utf8.h"
#include "ForgeScript/Tools/Json.h"

#include <fstream>
#include <sstream>

namespace ForgeScript {

	namespace {

		std::string ReadAssetDirectory(const std::filesystem::path& projectFile)
		{
			std::string text;
			Json project;
			std::string error;
			if (!ReadTextFile(projectFile, text) || !Json::Parse(text, project, error))
				return "Assets";
			const std::string& folder = project.GetString("AssetDirectory");
			return folder.empty() ? std::string("Assets") : folder;
		}

	}

	std::filesystem::path FindProjectAssetFolder(const std::filesystem::path& scriptPath)
	{
		std::error_code error;
		const std::filesystem::path script = std::filesystem::absolute(scriptPath, error).lexically_normal();
		for (std::filesystem::path folder = script.parent_path(); !folder.empty(); folder = folder.parent_path())
		{
			for (const auto& entry : std::filesystem::directory_iterator(folder, error))
			{
				if (entry.path().extension() == ".bproject")
					return folder / PathFromUtf8(ReadAssetDirectory(entry.path()));
			}
			if (folder == folder.parent_path())
				break;
		}
		return {};
	}

	std::filesystem::path FindUseFolder(const std::filesystem::path& scriptPath)
	{
		const std::filesystem::path assets = FindProjectAssetFolder(scriptPath);
		if (!assets.empty())
			return assets;
		std::error_code error;
		const std::filesystem::path scriptFolder = std::filesystem::absolute(scriptPath, error).lexically_normal().parent_path();
		return scriptFolder.empty() ? std::filesystem::path(".") : scriptFolder;
	}

	std::filesystem::path ResolveUsePath(const std::filesystem::path& useFolder, const std::string& name)
	{
		if (!CheckUsePath(name).empty())
			return {};
		std::filesystem::path candidate = useFolder / PathFromUtf8(name);
		if (!candidate.has_extension())
			candidate += ".forge";
		return IsInsideFolder(useFolder, candidate) ? candidate : std::filesystem::path();
	}

	bool IsInsideFolder(const std::filesystem::path& folder, const std::filesystem::path& file)
	{
		std::error_code error;
		const std::filesystem::path base = std::filesystem::weakly_canonical(std::filesystem::absolute(folder, error), error);
		if (error)
			return false;
		const std::filesystem::path target = std::filesystem::weakly_canonical(std::filesystem::absolute(file, error), error);
		if (error)
			return false;
		const std::filesystem::path relative = target.lexically_relative(base);
		return !relative.empty() && *relative.begin() != "..";
	}

	bool ReadTextFile(const std::filesystem::path& path, std::string& outText)
	{
		std::ifstream file(path, std::ios::binary);
		if (!file)
			return false;
		std::stringstream buffer;
		buffer << file.rdbuf();
		outText = buffer.str();
		return true;
	}

	std::filesystem::path PathFromUtf8(const std::string& text)
	{
		// Windows turns the path into UTF-16, and throws for bytes that aren't UTF-8. A damaged name or
		// URI must not end a tool, so those bytes become U+FFFD, which no file is named with by accident.
		const std::string valid = Utf8::ReplaceInvalid(text);
		return std::filesystem::path(std::u8string(valid.begin(), valid.end()));
	}

	std::string PathToUtf8(const std::filesystem::path& path)
	{
		const std::u8string text = path.u8string();
		return std::string(text.begin(), text.end());
	}

	std::string GenericPathToUtf8(const std::filesystem::path& path)
	{
		const std::u8string text = path.generic_u8string();
		return std::string(text.begin(), text.end());
	}

}
