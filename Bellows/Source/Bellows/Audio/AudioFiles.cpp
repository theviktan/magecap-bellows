#include "bwpch.h"
#include "Bellows/Audio/AudioFiles.h"

#include "Bellows/Asset/AssetPack.h"
#include "Bellows/Core/FileSystem.h"

#include <algorithm>
#include <cstddef>
#include <new>

namespace Bellows {

	namespace {

		// An open file: one in a pack with its read position, or one miniaudio opened on disk.
		struct OpenFile
		{
			const AssetPackReader* Pack = nullptr;
			const AssetPackEntry* Entry = nullptr;
			uint64_t Cursor = 0;
			ma_vfs_file DiskFile = nullptr;
		};

		AudioFiles& Self(ma_vfs* vfs)
		{
			return *reinterpret_cast<AudioFiles*>(vfs);
		}

		ma_result Open(ma_vfs* vfs, const char* path, ma_uint32 openMode, ma_vfs_file* file)
		{
			if (!path || !file)
				return MA_INVALID_ARGS;
			FileSystem::PackedFile packed;
			if (FileSystem::IsInPackFolder(std::filesystem::path(path), &packed) && packed.Entry)
			{
				if ((openMode & MA_OPEN_MODE_WRITE) != 0)
					return MA_ACCESS_DENIED;
				*file = new (std::nothrow) OpenFile { packed.Pack, packed.Entry, 0, nullptr };
				return *file ? MA_SUCCESS : MA_OUT_OF_MEMORY;
			}
			ma_vfs_file diskFile = nullptr;
			const ma_result result = ma_vfs_open(&Self(vfs).Disk, path, openMode, &diskFile);
			if (result != MA_SUCCESS)
				return result;
			OpenFile* opened = new (std::nothrow) OpenFile { nullptr, nullptr, 0, diskFile };
			if (!opened)
			{
				ma_vfs_close(&Self(vfs).Disk, diskFile);
				return MA_OUT_OF_MEMORY;
			}
			*file = opened;
			return MA_SUCCESS;
		}

		ma_result OpenW(ma_vfs* vfs, const wchar_t* path, ma_uint32 openMode, ma_vfs_file* file)
		{
			if (!path || !file)
				return MA_INVALID_ARGS;
			ma_vfs_file diskFile = nullptr;
			const ma_result result = ma_vfs_open_w(&Self(vfs).Disk, path, openMode, &diskFile);
			if (result != MA_SUCCESS)
				return result;
			OpenFile* opened = new (std::nothrow) OpenFile { nullptr, nullptr, 0, diskFile };
			if (!opened)
			{
				ma_vfs_close(&Self(vfs).Disk, diskFile);
				return MA_OUT_OF_MEMORY;
			}
			*file = opened;
			return MA_SUCCESS;
		}

		ma_result Close(ma_vfs* vfs, ma_vfs_file file)
		{
			OpenFile* opened = static_cast<OpenFile*>(file);
			if (!opened)
				return MA_INVALID_ARGS;
			const ma_result result = opened->DiskFile ? ma_vfs_close(&Self(vfs).Disk, opened->DiskFile) : MA_SUCCESS;
			delete opened;
			return result;
		}

		ma_result Read(ma_vfs* vfs, ma_vfs_file file, void* destination, size_t size, size_t* bytesRead)
		{
			OpenFile* opened = static_cast<OpenFile*>(file);
			if (bytesRead)
				*bytesRead = 0;
			if (!opened || (!destination && size > 0))
				return MA_INVALID_ARGS;
			if (opened->DiskFile)
				return ma_vfs_read(&Self(vfs).Disk, opened->DiskFile, destination, size, bytesRead);
			const uint64_t left = opened->Entry->Size - std::min(opened->Cursor, opened->Entry->Size);
			const size_t count = static_cast<size_t>(std::min<uint64_t>(size, left));
			if (count > 0 && !opened->Pack->ReadRange(*opened->Entry, opened->Cursor, destination, count))
				return MA_IO_ERROR;
			opened->Cursor += count;
			if (bytesRead)
				*bytesRead = count;
			return count == 0 && size > 0 ? MA_AT_END : MA_SUCCESS;
		}

		ma_result Write(ma_vfs* vfs, ma_vfs_file file, const void* source, size_t size, size_t* bytesWritten)
		{
			OpenFile* opened = static_cast<OpenFile*>(file);
			if (!opened)
				return MA_INVALID_ARGS;
			if (opened->DiskFile)
				return ma_vfs_write(&Self(vfs).Disk, opened->DiskFile, source, size, bytesWritten);
			return MA_ACCESS_DENIED;
		}

		ma_result Seek(ma_vfs* vfs, ma_vfs_file file, ma_int64 offset, ma_seek_origin origin)
		{
			OpenFile* opened = static_cast<OpenFile*>(file);
			if (!opened)
				return MA_INVALID_ARGS;
			if (opened->DiskFile)
				return ma_vfs_seek(&Self(vfs).Disk, opened->DiskFile, offset, origin);
			const int64_t base = origin == ma_seek_origin_start ? 0
				: origin == ma_seek_origin_current ? static_cast<int64_t>(opened->Cursor) : static_cast<int64_t>(opened->Entry->Size);
			const int64_t position = base + offset;
			if (position < 0 || position > static_cast<int64_t>(opened->Entry->Size))
				return MA_BAD_SEEK;
			opened->Cursor = static_cast<uint64_t>(position);
			return MA_SUCCESS;
		}

		ma_result Tell(ma_vfs* vfs, ma_vfs_file file, ma_int64* cursor)
		{
			OpenFile* opened = static_cast<OpenFile*>(file);
			if (!opened || !cursor)
				return MA_INVALID_ARGS;
			if (opened->DiskFile)
				return ma_vfs_tell(&Self(vfs).Disk, opened->DiskFile, cursor);
			*cursor = static_cast<ma_int64>(opened->Cursor);
			return MA_SUCCESS;
		}

		ma_result Info(ma_vfs* vfs, ma_vfs_file file, ma_file_info* info)
		{
			OpenFile* opened = static_cast<OpenFile*>(file);
			if (!opened || !info)
				return MA_INVALID_ARGS;
			if (opened->DiskFile)
				return ma_vfs_info(&Self(vfs).Disk, opened->DiskFile, info);
			info->sizeInBytes = opened->Entry->Size;
			return MA_SUCCESS;
		}

	}

	static_assert(offsetof(AudioFiles, Callbacks) == 0, "miniaudio passes the AudioFiles object as its ma_vfs*");

	bool AudioFiles::Init()
	{
		Callbacks.onOpen = Open;
		Callbacks.onOpenW = OpenW;
		Callbacks.onClose = Close;
		Callbacks.onRead = Read;
		Callbacks.onWrite = Write;
		Callbacks.onSeek = Seek;
		Callbacks.onTell = Tell;
		Callbacks.onInfo = Info;
		return ma_default_vfs_init(&Disk, nullptr) == MA_SUCCESS;
	}

}
