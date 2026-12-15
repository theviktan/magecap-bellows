#pragma once

#include <miniaudio.h>

namespace Bellows {

	// miniaudio's file access for the engine: a file in a mounted pack (FileSystem::MountPack) is read
	// from the pack, every other file from disk as miniaudio does it itself. Streamed sounds read
	// their file a piece at a time, so the pack serves any part of a file.
	struct AudioFiles
	{
		ma_vfs_callbacks Callbacks {};	// First, so miniaudio's ma_vfs* is this object
		ma_default_vfs Disk {};

		bool Init();
	};

}
