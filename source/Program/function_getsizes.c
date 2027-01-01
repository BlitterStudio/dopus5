/*

Directory Opus 5
Original APL release version 5.82
Copyright 1993-2012 Jonathan Potter & GP Software

This program is free software; you can redistribute it and/or
modify it under the terms of the AROS Public License version 1.1.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
AROS Public License for more details.

The release of Directory Opus 5 under the GPL in NO WAY affects
the existing commercial status of Directory Opus for Windows.

For more information on Directory Opus for Windows please see:

				 http://www.gpsoft.com.au

*/

#include "dopus.h"

// Steps of the progress bar for each selected entry: a directory moves the
// bar through its steps as the entries directly inside it are done
#define GETSIZES_STEPS 100

struct getsizes_progress
{
	ULONG base;		// Steps of the entries that are done
	ULONG shown;	// Steps that the bar shows
	ULONG entries;	// Entries directly inside the directory being scanned
	ULONG done;		// How many of them are done
};

// Number of entries directly inside a directory
static ULONG getsizes_count_entries(FunctionHandle *handle, FunctionEntry *entry)
{
	struct FileInfoBlock *fib = (struct FileInfoBlock *)handle->s_info;
	BPTR lock;
	ULONG count = 0;

	function_build_source(handle, entry, handle->work_buffer);
	if ((lock = Lock(handle->work_buffer, ACCESS_READ)))
	{
		// The sizes are not needed. After an abort the caller stops at the next entry
		if (Examine(lock, fib) && fib->fib_DirEntryType > 0)
			while (ExNext(lock, fib) && !function_check_abort(handle))
				++count;
		UnLock(lock);
	}
	return count;
}

// Show that a selected directory is next; scan is set if it will be entered
static void getsizes_start_dir(FunctionHandle *handle,
							   FunctionEntry *entry,
							   struct getsizes_progress *progress,
							   short count,
							   BOOL scan)
{
	// The entries before this one are done
	progress->base = (ULONG)(count - 1) * GETSIZES_STEPS;
	progress->shown = progress->base;
	function_progress_update(handle, entry, progress->shown);

	progress->done = 0;
	progress->entries = (scan) ? getsizes_count_entries(handle, entry) : 0;
}

// Move the bar when an entry directly inside the directory being scanned is done
static void getsizes_entry_done(FunctionHandle *handle, FunctionEntry *entry, struct getsizes_progress *progress)
{
	ULONG step;

	if (progress->entries == 0 || !(entry->flags & FUNCENTF_RECURSE) || handle->recurse_depth != 1 ||
		(entry->type >= 0 && !(entry->flags & FUNCENTF_EXITED)))
		return;

	// The bar reaches the end of the directory's steps only when it is done
	step = ++progress->done * GETSIZES_STEPS / progress->entries;
	if (step >= GETSIZES_STEPS)
		step = GETSIZES_STEPS - 1;

	// Update progress indicator when the bar moves
	if (progress->base + step != progress->shown)
	{
		progress->shown = progress->base + step;
		function_progress_update(handle, entry, progress->shown);
	}
}

// GETSIZES, CHECKFIT, CLEARSIZES
DOPUS_FUNC(function_getsizes)
{
	FunctionEntry *entry;
	PathNode *path;
	short ret = 1, count = 1;
	struct getsizes_progress progress = {0};
#ifdef USE_64BIT
	UQUAD total_blocks, dest_blocks;
#else
	long total_blocks, dest_blocks;
#endif
	char *req_text = 0;
	short clear = 0;
	Lister *lister;
	DirBuffer *buffer = 0;
	BPTR slock;
	D_S(struct InfoData, sinfo)

	// Get current lister
	if ((lister = function_lister_current(&handle->source_paths)))
		buffer = function_path_buffer(handle->source_paths.current);

	// Get source lister block size
	if (buffer && (slock = Lock(buffer->buf_Path, ACCESS_READ)))
	{
		// Get info
		if (Info(slock, sinfo) && sinfo->id_BytesPerBlock > 0)
			handle->source_block_size = sinfo->id_BytesPerBlock;
		else
			handle->source_block_size = 512;
		UnLock(slock);
	}
	else
	{
		handle->source_block_size = 512;
	}

	// Clear sizes?
	if (command->function == FUNC_UNBYTE)
	{
		clear = 2;
		handle->instruction_flags = INSTF_WANT_DIRS;
	}
	else
	{
		// Allow recursive directories
		handle->instruction_flags = INSTF_RECURSE_DIRS | INSTF_WANT_DIRS | INSTF_WANT_DIRS_END;

		// GetSizes with clear option?
		if (instruction->funcargs && instruction->funcargs->FA_Arguments[0])
			clear = 1;
	}

	// Display progress requester
	if (clear < 2)
		function_progress_on(handle,
							 GetString(&locale, MSG_SCANNING_DIRECTORIES),
							 handle->entry_count * GETSIZES_STEPS,
							 PWF_FILENAME | PWF_GRAPH);

	// If check fit, allocate requester text
	if (command->function == FUNC_CHECKFIT && (req_text = AllocVec(2048, 0)))
	{
		strcpy(req_text, GetString(&locale, MSG_CHECK_FIT_RESULTS));
	}

	// Go through destination paths
	path = function_path_next(&handle->dest_paths);
	FOREVER
	{
		// Zero destination blocks
		total_blocks = 0;
#ifdef USE_64BIT
		dest_blocks = (UQUAD)-1;
#else
		dest_blocks = -1;
#endif

		// Got a destination path (for checkfit)?
		if (path && command->function == FUNC_CHECKFIT)
		{
			BPTR lock;
			D_S(struct InfoData, info)

			// RAM?
			if (strncmp(path->path, "RAM:", 4) == 0)
			{
				// Kludge for RAM
				dest_blocks = AvailMem(MEMF_ANY) >> 10;
				if (dest_blocks > 2)
					dest_blocks -= 2;
				else
					dest_blocks = 0;
				info->id_BytesPerBlock = 1024;
				info->id_DiskType = ID_FFS_DISK;
			}

			// Get disk information
			else if ((lock = Lock(path->path, ACCESS_READ)))
			{
				// Get info
				if (Info(lock, info) && info->id_BytesPerBlock > 0)
				{
					// Number of blocks free
					ULONG num_blocks = (ULONG)info->id_NumBlocks;
					ULONG used_blocks = (ULONG)info->id_NumBlocksUsed;
					dest_blocks = (used_blocks < num_blocks) ? (num_blocks - used_blocks) : 0;
				}
				else
				{
					info->id_BytesPerBlock = 512;
					info->id_DiskType = ID_FFS_DISK;
				}
				UnLock(lock);
			}

			// Couldn't lock; assume FFS
			else
			{
				info->id_BytesPerBlock = 512;
				info->id_DiskType = ID_FFS_DISK;
			}

			// Get block size
			handle->dest_block_size = info->id_BytesPerBlock;
			handle->dest_data_block_size = info->id_BytesPerBlock;

			// Old file system?
			if (info->id_DiskType == ID_DOS_DISK || info->id_DiskType == ID_INTER_DOS_DISK ||
				info->id_DiskType == ID_FASTDIR_DOS_DISK)
				handle->dest_data_block_size -= 24;
		}

		// Otherwise, assume FFS for fun
		else
		{
			handle->dest_block_size = 512;
			handle->dest_data_block_size = 512;
		}

		// Go through files
		while ((entry = function_get_entry(handle)))
		{
			short file_ok = 0;
			DirEntry *dirent = 0;

			// Check abort
			if (function_check_abort(handle))
			{
				ret = 0;
				break;
			}

			// Get directory entry
			if (entry->entry)
				dirent = entry->entry;
			else if (buffer)
			{
				dirent = find_entry(&buffer->entry_list, entry->name, 0, buffer->more_flags & DWF_CASE);
				entry->entry = dirent;
			}

			// Got entry?
			if (dirent)
			{
				// Top-level directory?
				if (entry->type >= ENTRY_DIRECTORY && (clear == 2 || entry->flags & FUNCENTF_ENTERED) &&
					!(entry->flags & FUNCENTF_ICON_ACTION))
				{
					// Clear size?
					if (clear)
					{
						// Got a buffer?
						if (buffer)
						{
							// Remove from buffer counts
							buffer->buf_TotalBytes[0] -= dirent->de_Size;

							// Selected?
							if (dirent->de_Flags & ENTF_SELECTED)
								buffer->buf_SelectedBytes[0] -= dirent->de_Size;
						}

						// Clear size
						dirent->de_Size = 0;
						dirent->de_Flags &= ~ENTF_NO_SIZE;
						file_ok = 0;
					}

					// Not clear sizes command?
					if (clear < 2)
					{
						// Ok to enter
						file_ok = 1;

						// Already have a size?
						if (dirent->de_Size > 0)
						{
							// If check fit, see if block size is ok
							if (command->function != FUNC_CHECKFIT ||
								dirent->de_dest_blocksize == handle->dest_data_block_size)
							{
								// Don't need to do directory
								total_blocks += dirent->de_block_total;
								file_ok = 0;
							}
						}

						// Update progress indicator
						getsizes_start_dir(handle, entry, &progress, count, file_ok);
					}
				}

				// Check-fit?
				if (command->function == FUNC_CHECKFIT)
				{
					// Exited directory?
					if (entry->flags & FUNCENTF_EXITED && !(entry->flags & FUNCENTF_RECURSE))
					{
						// Add count to total
						total_blocks += dirent->de_block_total;
					}

					// Or a top-level file
					else if (entry->type < 0 && !(entry->flags & FUNCENTF_ICON_ACTION))
					{
						long fileListEntries;
#ifdef USE_64BIT
						UQUAD dataBlocks;
						UQUAD fileLists;
						UQUAD totalBlocks;
#else
						long dataBlocks;
						long fileLists;
						long totalBlocks;
#endif

						// Calculate block size of file
						fileListEntries = (handle->dest_block_size >> 2) - 56;
						if (handle->dest_data_block_size > 0 && fileListEntries > 0)
						{
							dataBlocks =
								(dirent->de_Size + handle->dest_data_block_size - 1) / handle->dest_data_block_size;
							fileLists = (dataBlocks + fileListEntries - 1) / fileListEntries;
							totalBlocks = dataBlocks + fileLists;

							// Increment count
							total_blocks += totalBlocks;
						}
					}
				}
			}

			// Update progress indicator inside a directory
			getsizes_entry_done(handle, entry, &progress);

			// Get next entry
			count += function_end_entry(handle, entry, file_ok);
		}

		// Aborted?
		if (!ret)
			break;

		// Doing check fit?
		if (req_text)
		{
			// Got available blocks?
#ifdef USE_64BIT
			if (dest_blocks != (UQUAD)-1)
#else
			if (dest_blocks != -1)
#endif
			{
#ifdef USE_64BIT
				int percent;

				// Fit completely?
				if (dest_blocks >= total_blocks)
					percent = 100;
				else if (dest_blocks == 0)
					percent = 0;
				else
				{
					// Get percent that will fit
					percent = (int)((dest_blocks * 100) / total_blocks);
				}

				// Build string
				lsprintf(handle->work_buffer,
						 "\n%s %s %ld%%",
						 (IPTR)path->path,
						 (IPTR)GetString(&locale, MSG_FIT),
						 percent);
#else
				ULONG percent;

				// Fit completely?
				if (dest_blocks >= total_blocks)
					percent = 100;
				else if (dest_blocks == 0 || total_blocks == 0)
					percent = 0;
				else
				{
					// Get percent that will fit
					percent = (ULONG)(((UQUAD)(ULONG)dest_blocks * 100) / (ULONG)total_blocks);
				}

				// Build string
				lsprintf(handle->work_buffer,
						 "\n%s %s %lu%%",
						 (IPTR)path->path,
						 (IPTR)GetString(&locale, MSG_FIT),
						 percent);
#endif
			}

			// No
			else
			{
#ifdef USE_64BIT
				char blocks[32];

				ItoaU64(&total_blocks, blocks, sizeof(blocks), 0);
				lsprintf(handle->work_buffer, "%s %s", (IPTR)blocks, (IPTR)GetString(&locale, MSG_BLOCKS_NEEDED));
#else
				lsprintf(handle->work_buffer, "%ld %s", total_blocks, (IPTR)GetString(&locale, MSG_BLOCKS_NEEDED));
#endif
			}

			// Add to requester text
			strcat(req_text, handle->work_buffer);
		}

		// Done with this path
		function_path_end(handle, &handle->dest_paths, 0);

		// Get next path
		if (command->function != FUNC_CHECKFIT || !(path = function_path_next(&handle->dest_paths)))
			break;

		// Start with first entry again
		handle->current_entry = (FunctionEntry *)handle->entry_list.lh_Head;
	}

	// Got a requester?
	if (req_text)
	{
		// If not aborted, show requester
		if (ret)
		{
			function_request(handle, req_text, 0, GetString(&locale, MSG_OKAY), 0);
		}
		FreeVec(req_text);
	}
	return ret;
}
