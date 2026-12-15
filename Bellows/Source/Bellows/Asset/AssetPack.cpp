#include "bwpch.h"
#include "Bellows/Asset/AssetPack.h"

#include "Bellows/Serialization/BinaryStream.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <system_error>

namespace Bellows {

	namespace {

		constexpr char c_Magic[4] = { 'B', 'P', 'A', 'K' };
		// Magic, version, then the table's offset and size.
		constexpr uint64_t c_HeaderSize = 4 + 4 + 8 + 8;
		constexpr size_t c_MaxEntries = size_t(1) << 22;

		std::FILE* OpenFile(const std::filesystem::path& path, bool write)
		{
#if defined(BW_PLATFORM_WINDOWS)
			return _wfopen(path.c_str(), write ? L"wb" : L"rb");
#else
			return std::fopen(path.c_str(), write ? "wb" : "rb");
#endif
		}

		bool Seek(std::FILE* file, uint64_t offset)
		{
#if defined(BW_PLATFORM_WINDOWS)
			return _fseeki64(file, static_cast<long long>(offset), SEEK_SET) == 0;
#else
			return fseeko(file, static_cast<off_t>(offset), SEEK_SET) == 0;
#endif
		}

		uint64_t AlignUp(uint64_t value)
		{
			return (value + AssetPackReader::c_Alignment - 1) / AssetPackReader::c_Alignment * AssetPackReader::c_Alignment;
		}

		bool WriteAll(std::FILE* file, const void* data, size_t size)
		{
			return size == 0 || std::fwrite(data, 1, size, file) == size;
		}

		std::string Fold(std::string_view text)
		{
			std::string folded(text);
			for (char& c : folded)
			{
				if (c >= 'A' && c <= 'Z')
					c = static_cast<char>(c - 'A' + 'a');
			}
			return folded;
		}

	}

	bool IsValidPackPath(std::string_view path)
	{
		if (path.empty() || path.size() > AssetPackReader::c_MaxPath || path.front() == '/' || path.find('\\') != std::string_view::npos
			|| path.find(':') != std::string_view::npos || path.find('\0') != std::string_view::npos)
			return false;
		size_t start = 0;
		while (start <= path.size())
		{
			const size_t end = std::min(path.find('/', start), path.size());
			const std::string_view part = path.substr(start, end - start);
			if (part.empty() || part == "." || part == "..")
				return false;
			start = end + 1;
		}
		return true;
	}

	bool AssetPackWriter::AddFile(const std::string& path, const std::filesystem::path& source)
	{
		return Add({ path, source, {} });
	}

	bool AssetPackWriter::AddBytes(const std::string& path, std::vector<uint8_t> bytes)
	{
		return Add({ path, {}, std::move(bytes) });
	}

	bool AssetPackWriter::Add(PendingFile file)
	{
		if (!IsValidPackPath(file.Path))
			return false;
		for (const PendingFile& existing : m_Files)
		{
			if (existing.Path == file.Path)
				return false;
		}
		m_Files.push_back(std::move(file));
		return true;
	}

	bool AssetPackWriter::Finish(const std::filesystem::path& file, std::string& error, uint64_t* totalBytes)
	{
		std::sort(m_Files.begin(), m_Files.end(), [](const PendingFile& a, const PendingFile& b) { return a.Path < b.Path; });

		// Written beside the pack and renamed over it once whole, so a failed export leaves no half pack.
		const std::filesystem::path temporary = file.string() + ".writing";
		std::FILE* out = OpenFile(temporary, true);
		if (!out)
		{
			error = "could not create '" + file.string() + "'";
			return false;
		}
		auto fail = [&](const std::string& message)
		{
			std::fclose(out);
			std::error_code removeError;
			std::filesystem::remove(temporary, removeError);
			error = message;
			return false;
		};

		const std::vector<uint8_t> header(c_HeaderSize, 0);
		if (!WriteAll(out, header.data(), header.size()))
			return fail("could not write '" + file.string() + "'");
		uint64_t position = c_HeaderSize;
		std::vector<AssetPackEntry> entries;
		entries.reserve(m_Files.size());
		std::vector<char> chunk(1 << 20);
		for (const PendingFile& pending : m_Files)
		{
			const uint64_t start = AlignUp(position);
			const std::vector<uint8_t> padding(static_cast<size_t>(start - position), 0);
			if (!WriteAll(out, padding.data(), padding.size()))
				return fail("could not write '" + file.string() + "'");
			uint64_t size = 0;
			if (pending.Source.empty())
			{
				if (!WriteAll(out, pending.Bytes.data(), pending.Bytes.size()))
					return fail("could not write '" + file.string() + "'");
				size = pending.Bytes.size();
			}
			else
			{
				std::ifstream in(pending.Source, std::ios::binary);
				if (!in)
					return fail("could not read '" + pending.Source.string() + "'");
				while (in)
				{
					in.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
					const size_t read = static_cast<size_t>(in.gcount());
					if (!WriteAll(out, chunk.data(), read))
						return fail("could not write '" + file.string() + "'");
					size += read;
				}
				if (in.bad())
					return fail("could not read '" + pending.Source.string() + "'");
			}
			entries.push_back({ pending.Path, start, size });
			position = start + size;
		}

		BinaryWriter table;
		table.Write(static_cast<uint32_t>(entries.size()));
		for (const AssetPackEntry& entry : entries)
		{
			table.WriteString(entry.Path);
			table.Write(entry.Offset);
			table.Write(entry.Size);
		}
		const uint64_t tableOffset = position;
		const uint64_t tableSize = table.GetBytes().size();
		BinaryWriter head;
		head.Write(c_Magic);
		head.Write(AssetPackReader::c_Version);
		head.Write(tableOffset);
		head.Write(tableSize);
		if (!WriteAll(out, table.GetBytes().data(), table.GetBytes().size()) || !Seek(out, 0)
			|| !WriteAll(out, head.GetBytes().data(), head.GetBytes().size()))
			return fail("could not write '" + file.string() + "'");
		if (std::fclose(out) != 0)
		{
			std::error_code removeError;
			std::filesystem::remove(temporary, removeError);
			error = "could not write '" + file.string() + "'";
			return false;
		}
		std::error_code renameError;
		std::filesystem::rename(temporary, file, renameError);
		if (renameError)
		{
			std::filesystem::remove(temporary, renameError);
			error = "could not write '" + file.string() + "'";
			return false;
		}
		if (totalBytes)
			*totalBytes = tableOffset + tableSize;
		return true;
	}

	AssetPackReader::~AssetPackReader()
	{
		if (m_File)
			std::fclose(m_File);
	}

	Scope<AssetPackReader> AssetPackReader::Open(const std::filesystem::path& file, std::string& error)
	{
		std::error_code sizeError;
		const uint64_t fileSize = std::filesystem::file_size(file, sizeError);
		Scope<AssetPackReader> reader(new AssetPackReader());
		reader->m_File = sizeError ? nullptr : OpenFile(file, false);
		if (!reader->m_File)
		{
			error = "could not be opened";
			return nullptr;
		}
		return Parse(std::move(reader), fileSize, error);
	}

	Scope<AssetPackReader> AssetPackReader::OpenBytes(std::vector<uint8_t> bytes, std::string& error)
	{
		Scope<AssetPackReader> reader(new AssetPackReader());
		const uint64_t size = bytes.size();
		reader->m_Bytes = std::move(bytes);
		return Parse(std::move(reader), size, error);
	}

	Scope<AssetPackReader> AssetPackReader::Parse(Scope<AssetPackReader> reader, uint64_t fileSize, std::string& error)
	{
		uint8_t headerBytes[c_HeaderSize] = {};
		if (fileSize < c_HeaderSize || !reader->ReadAt(0, headerBytes, c_HeaderSize))
		{
			error = "isn't an asset pack";
			return nullptr;
		}
		BinaryReader header(std::span<const uint8_t>(headerBytes, c_HeaderSize));
		char magic[4] = {};
		uint32_t version = 0;
		uint64_t tableOffset = 0, tableSize = 0;
		header.Read(magic);
		header.Read(version);
		header.Read(tableOffset);
		header.Read(tableSize);
		if (std::memcmp(magic, c_Magic, sizeof(c_Magic)) != 0)
		{
			error = "isn't an asset pack";
			return nullptr;
		}
		if (version != c_Version)
		{
			error = version > c_Version ? "was made by a newer version of Bellows" : "was made by an older version of Bellows";
			return nullptr;
		}
		error = "is damaged";
		if (tableOffset < c_HeaderSize || tableOffset > fileSize || tableSize != fileSize - tableOffset || tableSize > (uint64_t(1) << 31))
			return nullptr;

		std::vector<uint8_t> tableBytes(static_cast<size_t>(tableSize));
		if (!reader->ReadAt(tableOffset, tableBytes.data(), tableSize))
			return nullptr;
		BinaryReader table(tableBytes);
		uint32_t count = 0;
		if (!table.ReadCount(count, c_MaxEntries))
			return nullptr;
		reader->m_Entries.resize(count);
		uint64_t dataEnd = c_HeaderSize;
		for (size_t i = 0; i < reader->m_Entries.size(); i++)
		{
			AssetPackEntry& entry = reader->m_Entries[i];
			table.ReadString(entry.Path, c_MaxPath);
			table.Read(entry.Offset);
			table.Read(entry.Size);
			// In order, inside the data and after the last file, on the alignment the writer keeps.
			if (!table.IsGood() || !IsValidPackPath(entry.Path) || (i > 0 && !(reader->m_Entries[i - 1].Path < entry.Path))
				|| entry.Offset % c_Alignment != 0 || entry.Offset < dataEnd || entry.Offset > tableOffset || entry.Size > tableOffset - entry.Offset)
				return nullptr;
			dataEnd = entry.Offset + entry.Size;
		}
		if (!table.IsAtEnd())
			return nullptr;
		reader->m_Folded.reserve(reader->m_Entries.size());
		for (size_t i = 0; i < reader->m_Entries.size(); i++)
			reader->m_Folded.emplace_back(Fold(reader->m_Entries[i].Path), i);
		std::stable_sort(reader->m_Folded.begin(), reader->m_Folded.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
		error.clear();
		return reader;
	}

	const AssetPackEntry* AssetPackReader::Find(std::string_view path) const
	{
		const auto it = std::lower_bound(m_Entries.begin(), m_Entries.end(), path,
			[](const AssetPackEntry& entry, std::string_view value) { return entry.Path < value; });
		if (it != m_Entries.end() && it->Path == path)
			return &*it;
		const std::string folded = Fold(path);
		const auto other = std::lower_bound(m_Folded.begin(), m_Folded.end(), folded,
			[](const std::pair<std::string, size_t>& entry, const std::string& value) { return entry.first < value; });
		return other != m_Folded.end() && other->first == folded ? &m_Entries[other->second] : nullptr;
	}

	bool AssetPackReader::HasFolder(std::string_view path) const
	{
		if (path.empty())
			return !m_Entries.empty();
		const std::string prefix = Fold(path) + "/";
		const auto it = std::lower_bound(m_Folded.begin(), m_Folded.end(), prefix,
			[](const std::pair<std::string, size_t>& entry, const std::string& value) { return entry.first < value; });
		return it != m_Folded.end() && it->first.compare(0, prefix.size(), prefix) == 0;
	}

	Buffer AssetPackReader::Read(const AssetPackEntry& entry) const
	{
		Buffer buffer;
		buffer.Allocate(entry.Size);
		if (entry.Size > 0 && !ReadAt(entry.Offset, buffer.Data(), entry.Size))
			return {};
		return buffer;
	}

	bool AssetPackReader::ReadRange(const AssetPackEntry& entry, uint64_t offset, void* destination, uint64_t size) const
	{
		if (offset > entry.Size || size > entry.Size - offset)
			return false;
		return size == 0 || ReadAt(entry.Offset + offset, destination, size);
	}

	bool AssetPackReader::ReadAt(uint64_t offset, void* destination, uint64_t size) const
	{
		if (!m_File)
		{
			if (offset > m_Bytes.size() || size > m_Bytes.size() - offset)
				return false;
			std::memcpy(destination, m_Bytes.data() + offset, static_cast<size_t>(size));
			return true;
		}
		std::lock_guard lock(m_Mutex);
		return Seek(m_File, offset) && std::fread(destination, 1, static_cast<size_t>(size), m_File) == size;
	}

}
