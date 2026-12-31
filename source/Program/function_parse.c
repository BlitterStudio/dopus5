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
#include <limits.h>

#define MAXPARSEDEPTH 10

static void function_parse_instruction(FunctionHandle *, const char *, size_t, unsigned char *, ULONG *);
static int function_prepare_dest_entries(FunctionHandle *handle, PathNode **dest_path, InstructionParsed *ins);

// Parse the arguments of a command, and clear the flags for what they supply
static ULONG function_command_args(InstructionParsed *parse, ULONG flags)
{
	char *ptr;

	// ReadArgs parse
	if (!(parse->funcargs = ParseArgs(parse->command->template, parse->string)) || !parse->command->template_key)
		return flags;

	// Can this supply a source?
	if ((ptr = strchr(parse->command->template_key, FUNCKEY_SOURCE)))
	{
		// Source supplied?
		if ((ptr = (char *)parse->funcargs->FA_ArgArray[atoi(ptr + 1)]) && (strchr(ptr, ':') || strchr(ptr, '/')))
		{
			// Clear "need source" flag
			flags &= ~FUNCF_NEED_SOURCE;
		}
	}

	// Can this supply a destination?
	if ((ptr = strchr(parse->command->template_key, FUNCKEY_DIR)))
	{
		// Source supplied?
		if ((ptr = (char *)parse->funcargs->FA_ArgArray[atoi(ptr + 1)]) && (strchr(ptr, ':') || strchr(ptr, '/')))
		{
			// Clear "need dest" flag
			flags &= ~FUNCF_NEED_DEST;
		}
	}

	// Can this supply a file?
	if ((ptr = strchr(parse->command->template_key, FUNCKEY_FILE)) ||
		(ptr = strchr(parse->command->template_key, FUNCKEY_FILENO)))
	{
		// File supplied?
		if (parse->funcargs->FA_ArgArray[atoi(ptr + 1)])
		{
			// Clear "need files" flag
			flags &= ~FUNCF_NEED_ENTRIES;
			flags |= FUNCF_WANT_ENTRIES;
		}
	}

	// New argument?
	if ((ptr = strchr(parse->command->template_key, FUNCKEY_NEW)))
	{
		// New flag set?
		if (parse->funcargs->FA_ArgArray[atoi(ptr + 1)])
			parse->new_arg = 1;
	}

	return flags;
}

// Parse a function
int function_parse_function(FunctionHandle *handle)
{
	Cfg_Instruction *instruction, *next, *last_ins[MAXPARSEDEPTH];
	InstructionParsed *parse;
	Cfg_Function *function[MAXPARSEDEPTH];
	short user_depth, done_script = -1;
	BOOL extflag = 0, valid = TRUE;

	// Use the same allocation and expansion limit for the whole function.
	handle->command_line_length = environment->env->settings.command_line_length;
	if (handle->command_line_length < 256)
		handle->command_line_length = 256;

	// Clear table
	for (user_depth = 0; user_depth < MAXPARSEDEPTH; user_depth++)
	{
		last_ins[user_depth] = 0;
		function[user_depth] = 0;
	}

	// Initialise depth
	user_depth = 0;

	// Go through instructions
	for (instruction = (Cfg_Instruction *)handle->function->instructions.mlh_Head;
		 instruction && instruction->node.mln_Succ;
		 instruction = next)
	{
		char *ptr;
		ULONG flags = 0;
		CommandList *command = 0;

		// Get the next instruction
		next = (Cfg_Instruction *)instruction->node.mln_Succ;

		// Get initial string pointer
		ptr = instruction->string;

		// Internal command?
		if (instruction->type == INST_COMMAND)
		{
			short original = (handle->function->function.flags2 & FUNCF2_ORIGINAL) ? 1 : 0;

			// Get command
			if ((command = function_find_internal(&ptr, original)) ||
				(command = command_find_failed(&ptr, original)))
			{
				// Command that can be overridden by a script?
				if (command->flags & FUNCF_SCRIPT_OVERRIDE && done_script == -1)
				{
					// See if there's a script function
					if ((function[user_depth] = (Cfg_Function *)FindScript_Function(command->name)))
					{
						// Save next instruction
						last_ins[user_depth] = next;

						// Shift into script function
						next = (Cfg_Instruction *)function[user_depth]->instructions.mlh_Head;

						// Increment depth, set flag to say we're in a script function
						done_script = user_depth;
						++user_depth;
						continue;
					}
				}
			}
		}

		// Check nesting depth
		if (user_depth < MAXPARSEDEPTH)
		{
			// Internal command?
			if (command)
			{
				// User command?
				if (command->flags & FUNCF_EXTERNAL_FUNCTION &&
					strnicmp(command->stuff.module_name, "DOpus5:Commands/", 16) == 0)
				{
					// Load the function
					if ((function[user_depth] = function_load_function(command->stuff.module_name)))
					{
						// Valid instruction list?
						if (!(IsListEmpty((struct List *)&function[user_depth]->instructions)))
						{
							// Save next instruction
							last_ins[user_depth] = next;

							// Shift into that function
							next = (Cfg_Instruction *)function[user_depth]->instructions.mlh_Head;

							// Increment depth
							++user_depth;
							continue;
						}

						// Free the function
						FreeFunction(function[user_depth]);
						function[user_depth] = 0;
					}
				}
			}
		}

		// Skip labels
		if (instruction->type != INST_LABEL)
		{
			size_t length = ptr ? strlen(ptr) : 0;
			// Each bytecode consumes at least as many source bytes as it emits,
			// including the end marker for an unterminated requester or variable.
			// Expansion uses signed word positions with two bytes of lookahead.
			if (length > SHRT_MAX - 2 || !(parse = AllocMemH(handle->memory, sizeof(*parse) + length + 1)))
			{
				DisplayBeep(GUI->screen_pointer);
				valid = FALSE;
				break;
			}
			// Initialise
			parse->type = instruction->type;

			// Internal command?
			parse->command = command;

			// Parse instruction
			function_parse_instruction(handle, ptr, length, (unsigned char *)(parse + 1), &flags);
			parse->string = *(char *)(parse + 1) ? (unsigned char *)(parse + 1) : NULL;

			// Get command flags
			if (parse->command)
				flags |= parse->command->flags;

			// External command
			else
				extflag = 1;

			// If it's a command, parse it
			if (parse->string && parse->command && parse->command->template)
				flags = function_command_args(parse, flags);

			// Set function flags
			handle->func_flags |= flags;
			parse->flags |= flags;

			// Link instruction in
			AddTail((struct List *)&handle->func_instructions, (struct Node *)parse);
		}

		// Finished a user function?
		if (user_depth > 0 && !next->node.mln_Succ)
		{
			// Decrement depth
			--user_depth;

			// Add flags to collective value
			handle->func_additional_flags |= function[user_depth]->function.flags;

			// Continue on with original instruction
			next = last_ins[user_depth];
			last_ins[user_depth] = 0;

			// Was this function a script?
			if (done_script == user_depth)
			{
				// Clear script flag
				done_script = -1;

				// Unlock script lock
				FreeSemaphore(&GUI->scripts_lock);
			}

			// It was a user function
			else
			{
				// Free function
				FreeFunction(function[user_depth]);
			}

			// Clear function pointer
			function[user_depth] = 0;
		}
	}

	// Free user functions
	for (user_depth = 0; user_depth < MAXPARSEDEPTH; user_depth++)
	{
		// Check not a script function
		if (user_depth != done_script)
			FreeFunction(function[user_depth]);
	}

	// Script function remaining)
	if (done_script > -1)
	{
		// Unlock script lock
		FreeSemaphore(&GUI->scripts_lock);
	}

	// External command?
	if (extflag)
	{
		// Check function flags
		if (handle->function->function.flags & FUNCF_CD_SOURCE)
			handle->func_flags |= FUNCF_NEED_SOURCE;
		if (handle->function->function.flags & FUNCF_CD_DESTINATION)
			handle->func_flags |= FUNCF_NEED_DEST;

		// Need destination? Ok to ask for path
		if (handle->func_flags & FUNCF_NEED_DEST)
			handle->func_flags |= FUNCF_ASK_PATH;
	}

	return valid;
}

// Parse an instruction
static void function_parse_instruction(FunctionHandle *handle,
									   const char *string,
									   size_t func_len,
									   unsigned char *buffer,
									   ULONG *flags)
{
	size_t parse_pos, func_pos;

	// Clear flags and buffer
	*flags = 0;
	*buffer = 0;

	// Go through function string
	for (func_pos = 0, parse_pos = 0; func_pos < func_len; func_pos++)
	{
		// Start of a command sequence?
		if (string[func_pos] == '{')  // }
		{
			// Is there enough data left for a valid command?
			if (func_len - func_pos < 2)
			{
				buffer[parse_pos++] = string[func_pos];
				continue;
			}

			// Double-{ indicates a literal { is to be included }}
			if (string[func_pos + 1] == '{')  // }
			{
				buffer[parse_pos++] = '{';	// }
				++func_pos;
				continue;
			}

			// Increment function position
			++func_pos;

			// Look at command type
			switch (string[func_pos])
			{
			// Variable
			case 'v':
				if (string[func_pos] == 'v')
					buffer[parse_pos] = FUNC_VARIABLE;

			// Requester
			case 'R':
				if (string[func_pos] == 'R')
					buffer[parse_pos] = FUNC_REQUESTER;

				// Bump buffer position
				++parse_pos;

				// Look for end of argument
				for (++func_pos; func_pos < func_len; func_pos++)
				{
					// End of argument? {
					if (string[func_pos] == '}')
						break;

					// Store character in function buffer
					buffer[parse_pos++] = string[func_pos];
				}

				// Store "argument end" character
				buffer[parse_pos++] = FUNC_END_ARG;
				continue;

			// Query something
			case 'Q':
				buffer[parse_pos++] = FUNC_QUERY_INFO;
				buffer[parse_pos++] = string[func_pos + 1];

				// Query lister needs a source
				if (string[func_pos + 1] == 'l')
					*flags |= FUNCF_WANT_SOURCE;

				// Query destination needs a.. well.. destination
				else if (string[func_pos + 1] == 'd')
					*flags |= FUNCF_WANT_DEST;

				func_pos += 2;
				continue;

			// One file
			case 'o':

				// Last file?
				if (string[func_pos + 1] == 'u')
				{
					// Got a last file?
					if (handle->func_flags & FUNCF_LAST_FILE_FLAG)
						buffer[parse_pos] = FUNC_LAST_FILE;

					// Current file
					else
					{
						buffer[parse_pos] = FUNC_ONE_FILE_NO_UNSELECT;
						handle->func_flags |= FUNCF_LAST_FILE_FLAG;

						// Need or want?
						if (string[func_pos + 2] == '!')
						{
							*flags |= FUNCF_WANT_ENTRIES;
							++func_pos;
						}
						else
							*flags |= FUNCF_NEED_ENTRIES;
					}
					++func_pos;
				}

				// Current file
				else if (handle->func_flags & FUNCF_LAST_FILE_FLAG)
				{
					buffer[parse_pos] = FUNC_LAST_FILE;
					handle->func_flags &= ~FUNCF_LAST_FILE_FLAG;
				}
				else
				{
					buffer[parse_pos] = FUNC_ONE_FILE;

					// Need or want?
					if (string[func_pos + 1] == '!')
					{
						*flags |= FUNCF_WANT_ENTRIES;
						++func_pos;
					}
					else
						*flags |= FUNCF_NEED_ENTRIES;
				}

				// Quotes?
				if (string[func_pos + 1] == '`' || string[func_pos + 1] == '\'')
				{
					buffer[++parse_pos] = FUNC_QUOTES;
					++func_pos;
				}

				// No quotes
				else if (string[func_pos + 1] == '~')
				{
					buffer[++parse_pos] = FUNC_NO_QUOTES;
					++func_pos;
				}

				// Normal
				else
				{
					buffer[++parse_pos] = FUNC_NORMAL;
				}

				// Strip suffix?
				if (string[func_pos + 1] == '-')
				{
					buffer[++parse_pos] = FUNC_STRIP_SUFFIX;
					++func_pos;
				}

				// Bump buffer positions
				++func_pos;
				++parse_pos;
				break;

			// All files
			case 'O':
				buffer[parse_pos++] = FUNC_ALL_FILES;
				if (string[func_pos + 1] == '!')
				{
					*flags |= FUNCF_WANT_ENTRIES;
					++func_pos;
				}
				else
					*flags |= FUNCF_NEED_ENTRIES;

				// Quotes?
				if (string[func_pos + 1] == '`' || string[func_pos + 1] == '\'')
				{
					buffer[parse_pos++] = FUNC_QUOTES;
					++func_pos;
				}

				// No quotes
				else if (string[func_pos + 1] == '~')
				{
					buffer[parse_pos++] = FUNC_NO_QUOTES;
					++func_pos;
				}

				// Normal
				else
				{
					buffer[parse_pos++] = FUNC_NORMAL;
				}
				++func_pos;
				break;

			// One path
			case 'f':

				// Last file?
				if (string[func_pos + 1] == 'u')
				{
					// Got a last file?
					if (handle->func_flags & FUNCF_LAST_FILE_FLAG)
						buffer[parse_pos] = FUNC_LAST_PATH;

					// Current file
					else
					{
						buffer[parse_pos] = FUNC_ONE_PATH_NO_UNSELECT;
						handle->func_flags |= FUNCF_LAST_FILE_FLAG;

						// Need or want?
						if (string[func_pos + 2] == '!')
						{
							*flags |= FUNCF_WANT_ENTRIES;
							++func_pos;
						}
						else
							*flags |= FUNCF_NEED_ENTRIES;
					}
					++func_pos;
				}

				// Current file
				else if (handle->func_flags & FUNCF_LAST_FILE_FLAG)
				{
					buffer[parse_pos] = FUNC_LAST_PATH;
					handle->func_flags &= ~FUNCF_LAST_FILE_FLAG;
				}
				else
				{
					buffer[parse_pos] = FUNC_ONE_PATH;

					// Need or want?
					if (string[func_pos + 1] == '!')
					{
						*flags |= FUNCF_WANT_ENTRIES;
						++func_pos;
					}
					else
						*flags |= FUNCF_NEED_ENTRIES;
				}

				// Quotes?
				if (string[func_pos + 1] == '`' || string[func_pos + 1] == '\'')
				{
					buffer[++parse_pos] = FUNC_QUOTES;
					++func_pos;
				}

				// No quotes
				else if (string[func_pos + 1] == '~')
				{
					buffer[++parse_pos] = FUNC_NO_QUOTES;
					++func_pos;
				}

				// Normal
				else
				{
					buffer[++parse_pos] = FUNC_NORMAL;
				}

				// Strip suffix?
				if (string[func_pos + 1] == '-')
				{
					buffer[++parse_pos] = FUNC_STRIP_SUFFIX;
					++func_pos;
				}

				// Bump buffer positions
				++func_pos;
				++parse_pos;
				break;

			// All paths
			case 'F':
				buffer[parse_pos++] = FUNC_ALL_PATHS;
				if (string[func_pos + 1] == '!')
				{
					*flags |= FUNCF_WANT_ENTRIES;
					++func_pos;
				}
				else
					*flags |= FUNCF_NEED_ENTRIES;

				// Quotes?
				if (string[func_pos + 1] == '`' || string[func_pos + 1] == '\'')
				{
					buffer[parse_pos++] = FUNC_QUOTES;
					++func_pos;
				}

				// No quotes
				else if (string[func_pos + 1] == '~')
				{
					buffer[parse_pos++] = FUNC_NO_QUOTES;
					++func_pos;
				}

				// Normal
				else
				{
					buffer[parse_pos++] = FUNC_NORMAL;
				}
				++func_pos;
				break;

			// Source directory
			case 's':
				buffer[parse_pos++] = FUNC_SOURCE;
				if (string[func_pos + 1] == '!')
				{
					*flags |= FUNCF_WANT_SOURCE;
					++func_pos;
				}
				else
					*flags |= FUNCF_NEED_SOURCE;
				++func_pos;
				break;

			// Destination directory
			case 'd':
				// Destination entry path/name
				if (string[func_pos + 1] == 'f' || string[func_pos + 1] == 'F' || string[func_pos + 1] == 'o' ||
					string[func_pos + 1] == 'O')
				{
					++func_pos;

					// One destination file
					if (string[func_pos] == 'o')
					{
						// Last file?
						if (string[func_pos + 1] == 'u')
						{
							// Got a last file?
							if (handle->func_flags & FUNCF_LAST_DEST_FILE_FLAG)
								buffer[parse_pos] = FUNC_DEST_LAST_FILE;

							// Current file
							else
							{
								buffer[parse_pos] = FUNC_DEST_ONE_FILE;
								handle->func_flags |= FUNCF_LAST_DEST_FILE_FLAG;

								// Need or want?
								if (string[func_pos + 2] == '!')
								{
									*flags |= FUNCF_WANT_DEST | FUNCF_WANT_DEST_ENTRIES;
									++func_pos;
								}
								else
									*flags |= FUNCF_NEED_DEST | FUNCF_NEED_DEST_ENTRIES;
							}
							++func_pos;
						}

						// Current file
						else if (handle->func_flags & FUNCF_LAST_DEST_FILE_FLAG)
						{
							buffer[parse_pos] = FUNC_DEST_LAST_FILE;
							handle->func_flags &= ~FUNCF_LAST_DEST_FILE_FLAG;
						}
						else
						{
							buffer[parse_pos] = FUNC_DEST_ONE_FILE;

							// Need or want?
							if (string[func_pos + 1] == '!')
							{
								*flags |= FUNCF_WANT_DEST | FUNCF_WANT_DEST_ENTRIES;
								++func_pos;
							}
							else
								*flags |= FUNCF_NEED_DEST | FUNCF_NEED_DEST_ENTRIES;
						}

						// Quotes?
						if (string[func_pos + 1] == '`' || string[func_pos + 1] == '\'')
						{
							buffer[++parse_pos] = FUNC_QUOTES;
							++func_pos;
						}

						// No quotes
						else if (string[func_pos + 1] == '~')
						{
							buffer[++parse_pos] = FUNC_NO_QUOTES;
							++func_pos;
						}

						// Normal
						else
						{
							buffer[++parse_pos] = FUNC_NORMAL;
						}

						// Strip suffix?
						if (string[func_pos + 1] == '-')
						{
							buffer[++parse_pos] = FUNC_STRIP_SUFFIX;
							++func_pos;
						}

						++func_pos;
						++parse_pos;
						break;
					}

					// All destination files
					if (string[func_pos] == 'O')
					{
						buffer[parse_pos++] = FUNC_DEST_ALL_FILES;
						if (string[func_pos + 1] == '!')
						{
							*flags |= FUNCF_WANT_DEST | FUNCF_WANT_DEST_ENTRIES;
							++func_pos;
						}
						else
							*flags |= FUNCF_NEED_DEST | FUNCF_NEED_DEST_ENTRIES;

						// Quotes?
						if (string[func_pos + 1] == '`' || string[func_pos + 1] == '\'')
						{
							buffer[parse_pos++] = FUNC_QUOTES;
							++func_pos;
						}

						// No quotes
						else if (string[func_pos + 1] == '~')
						{
							buffer[parse_pos++] = FUNC_NO_QUOTES;
							++func_pos;
						}

						// Normal
						else
						{
							buffer[parse_pos++] = FUNC_NORMAL;
						}
						++func_pos;
						break;
					}

					// One destination path
					if (string[func_pos] == 'f')
					{
						// Last file?
						if (string[func_pos + 1] == 'u')
						{
							// Got a last file?
							if (handle->func_flags & FUNCF_LAST_DEST_FILE_FLAG)
								buffer[parse_pos] = FUNC_DEST_LAST_PATH;

							// Current file
							else
							{
								buffer[parse_pos] = FUNC_DEST_ONE_PATH;
								handle->func_flags |= FUNCF_LAST_DEST_FILE_FLAG;

								// Need or want?
								if (string[func_pos + 2] == '!')
								{
									*flags |= FUNCF_WANT_DEST | FUNCF_WANT_DEST_ENTRIES;
									++func_pos;
								}
								else
									*flags |= FUNCF_NEED_DEST | FUNCF_NEED_DEST_ENTRIES;
							}
							++func_pos;
						}

						// Current file
						else if (handle->func_flags & FUNCF_LAST_DEST_FILE_FLAG)
						{
							buffer[parse_pos] = FUNC_DEST_LAST_PATH;
							handle->func_flags &= ~FUNCF_LAST_DEST_FILE_FLAG;
						}
						else
						{
							buffer[parse_pos] = FUNC_DEST_ONE_PATH;

							// Need or want?
							if (string[func_pos + 1] == '!')
							{
								*flags |= FUNCF_WANT_DEST | FUNCF_WANT_DEST_ENTRIES;
								++func_pos;
							}
							else
								*flags |= FUNCF_NEED_DEST | FUNCF_NEED_DEST_ENTRIES;
						}

						// Quotes?
						if (string[func_pos + 1] == '`' || string[func_pos + 1] == '\'')
						{
							buffer[++parse_pos] = FUNC_QUOTES;
							++func_pos;
						}

						// No quotes
						else if (string[func_pos + 1] == '~')
						{
							buffer[++parse_pos] = FUNC_NO_QUOTES;
							++func_pos;
						}

						// Normal
						else
						{
							buffer[++parse_pos] = FUNC_NORMAL;
						}

						// Strip suffix?
						if (string[func_pos + 1] == '-')
						{
							buffer[++parse_pos] = FUNC_STRIP_SUFFIX;
							++func_pos;
						}

						++func_pos;
						++parse_pos;
						break;
					}

					// All destination paths
					buffer[parse_pos++] = FUNC_DEST_ALL_PATHS;
					if (string[func_pos + 1] == '!')
					{
						*flags |= FUNCF_WANT_DEST | FUNCF_WANT_DEST_ENTRIES;
						++func_pos;
					}
					else
						*flags |= FUNCF_NEED_DEST | FUNCF_NEED_DEST_ENTRIES;

					// Quotes?
					if (string[func_pos + 1] == '`' || string[func_pos + 1] == '\'')
					{
						buffer[parse_pos++] = FUNC_QUOTES;
						++func_pos;
					}

					// No quotes
					else if (string[func_pos + 1] == '~')
					{
						buffer[parse_pos++] = FUNC_NO_QUOTES;
						++func_pos;
					}

					// Normal
					else
					{
						buffer[parse_pos++] = FUNC_NORMAL;
					}
					++func_pos;
					break;
				}

				buffer[parse_pos++] = FUNC_DEST;
				if (string[func_pos + 1] == '!')
				{
					*flags |= FUNCF_WANT_DEST;
					++func_pos;
				}
				else
					*flags |= FUNCF_NEED_DEST;
				++func_pos;
				break;

			// Public screen
			case 'p':
				buffer[parse_pos++] = FUNC_QUERY_INFO;
				buffer[parse_pos++] = 's';
				++func_pos;
				break;
			}
		}

		// Store character in buffer
		else
			buffer[parse_pos++] = string[func_pos];
	}

	// Null terminate
	buffer[parse_pos] = 0;
}

static int function_prepare_dest_entries(FunctionHandle *handle, PathNode **dest_path, InstructionParsed *ins)
{
	PathNode *path;

	path = function_path_current(&handle->dest_paths);
	if (dest_path)
		*dest_path = path;

	if (!path)
		return 0;

	if (path->path)
	{
		strcpy(handle->dest_path, path->path);
		if (handle->dest_path[0])
			AddPart(handle->dest_path, "", 512);
	}

	if (handle->dest_entry_path != path)
	{
		if (function_build_dest_list(handle, &path, ins) == -1)
			return -1;
		if (dest_path)
			*dest_path = path;
	}

	return handle->dest_entry_count;
}

// A filename modifier overrides the default quoting preference.
static short function_code_quotes(unsigned char modifier, short quote_extra)
{
	if (modifier == FUNC_QUOTES)
		return 2;
	if (modifier == FUNC_NO_QUOTES)
		return 0;
	return quote_extra;
}

// Append a complete substitution and keep the cursor at the terminator.
static BOOL function_append_text(char *buf, short *pos, short limit, const char *text)
{
	size_t length = strlen(text);
	if (length > (size_t)(limit - *pos))
		return FALSE;
	memcpy(buf + *pos, text, length + 1);
	*pos += length;
	return TRUE;
}

// Consecutive filename codes can share a single pair of AmigaDOS quotes.
static BOOL function_open_quote(char *buf, short *pos, short limit, BOOL *open, short requested)
{
	if (!requested || *open || (*pos && buf[*pos - 1] != ' '))
		return TRUE;
	if (*pos == limit)
		return FALSE;
	buf[(*pos)++] = '"';
	buf[*pos] = 0;
	*open = TRUE;
	return TRUE;
}

// Append one AmigaDOS filename, including any quotes and directory slash.
static int function_add_filename(char *buf, short limit, const char *path, const char *name, int no_quote, short slash)
{
	size_t start = strlen(buf), plen = path ? strlen(path) : 0, nlen = name ? strlen(name) : 0;
	BOOL quote = !no_quote && (!start || buf[start - 1] == ' ');
	char last = nlen ? name[nlen - 1] : plen ? path[plen - 1] : 0;
	size_t added;

	slash = slash && last && last != ':' && last != '/';
	added = plen + nlen + (quote ? 2 : 0) + slash;
	if (limit < 0 || start + added > (size_t)limit)
		return -1;
	buf += start;
	if (quote)
		*buf++ = '"';
	if (plen)
	{
		memcpy(buf, path, plen);
		buf += plen;
	}
	if (nlen)
	{
		memcpy(buf, name, nlen);
		buf += nlen;
	}
	if (slash)
		*buf++ = '/';
	if (quote)
		*buf++ = '"';
	*buf = 0;
	return added;
}

// A suffix following a group of selected names starts in the same quote context
// as its first name. Expand an independent suffix once, including its
// requesters. Selections drawing on the same list keep their original order.
typedef struct
{
	BOOL quote;
	BOOL preview;
} SelectionSuffix;

static int function_expand_instruction(FunctionHandle *,
									   InstructionParsed *,
									   unsigned char *,
									   char *,
									   SelectionSuffix *);

// These instructions consume a quote modifier immediately after their opcode.
static BOOL function_filename_code(unsigned char code)
{
	return code == FUNC_LAST_FILE || code == FUNC_LAST_PATH || (code >= FUNC_ONE_FILE && code <= FUNC_ALL_PATHS) ||
		   (code >= FUNC_DEST_LAST_FILE && code <= FUNC_ONE_PATH_NO_UNSELECT);
}

// A single item of the opposite lister advances a different entry list. Its
// value, subsequent last-name references and requester defaults are therefore
// the same whichever number of names this group ends up containing.
static BOOL function_other_single(unsigned char code, BOOL dest_group)
{
	if (dest_group)
		return code == FUNC_ONE_FILE || code == FUNC_ONE_PATH || code == FUNC_ONE_FILE_NO_UNSELECT ||
			   code == FUNC_ONE_PATH_NO_UNSELECT || code == FUNC_LAST_FILE || code == FUNC_LAST_PATH;
	return code == FUNC_DEST_ONE_FILE || code == FUNC_DEST_ONE_PATH || code == FUNC_DEST_LAST_FILE ||
		   code == FUNC_DEST_LAST_PATH;
}

// Look for selections of the same list and for requesters behind a group of names
static void function_scan_tail(const unsigned char *code, BOOL dest_group, BOOL *selects, BOOL *asks)
{
	for (; *code; ++code)
	{
		if (function_filename_code(*code))
		{
			if (!function_other_single(*code, dest_group))
				*selects = TRUE;
			if (code[1])
				++code;
		}
		else if (*code == FUNC_STRIP_SUFFIX)
			*selects = TRUE;
		else if (*code == FUNC_REQUESTER || *code == FUNC_VARIABLE)
		{
			if (*code == FUNC_REQUESTER)
				*asks = TRUE;
			while (code[1] && code[1] != FUNC_END_ARG)
				++code;
			if (code[1])
				++code;
		}
		else if (*code == FUNC_QUERY_INFO && code[1])
			++code;
	}
}

static int function_selection_limit(FunctionHandle *handle,
									InstructionParsed *ins,
									unsigned char *tail,
									char *line,
									BOOL quote,
									BOOL dest_group,
									short *max,
									char **expanded)
{
	SelectionSuffix suffix = {quote, FALSE};
	BOOL has_requester = FALSE;
	char *copy;
	size_t prefix;
	int result;

	if (!*tail && !quote)
		return PARSE_OK;

	function_scan_tail(tail, dest_group, &suffix.preview, &has_requester);
	prefix = strlen(line);
	if (suffix.preview && has_requester)
	{
		// Its answer or default can depend on a following selection. Leave the
		// rest of the line to those operations and run them in their own order.
		*max = prefix;
		return PARSE_OK;
	}
	if (!(copy = AllocVec(*max + 1, 0)))
		return PARSE_ABORT;
	memcpy(copy, line, prefix + 1);
	result = function_expand_instruction(handle, ins, tail, copy, &suffix);
	if (result == PARSE_OK)
	{
		size_t length = strlen(copy) - prefix;
		*max -= length;
		if (!suffix.preview)
		{
			memmove(copy, copy + prefix, length + 1);
			*expanded = copy;
			return PARSE_OK;
		}
	}
	FreeVec(copy);
	return result;
}

// Skip a requester or a selection in the preview of a suffix; FALSE if there is none
static BOOL function_preview_skip(const SelectionSuffix *suffix,
								  const unsigned char *instruction,
								  short func_len,
								  short *pos)
{
	if (!suffix || !suffix->preview)
		return FALSE;
	if (instruction[*pos] == FUNC_REQUESTER)
	{
		while (*pos + 1 < func_len && instruction[++*pos] != FUNC_END_ARG)
			;
		return TRUE;
	}
	if (function_filename_code(instruction[*pos]))
	{
		++*pos;
		return TRUE;
	}
	return instruction[*pos] == FUNC_STRIP_SUFFIX;
}

// Append the value of an environment variable; FALSE if it does not fit
static BOOL function_append_variable(FunctionHandle *handle,
									 const unsigned char *name,
									 size_t name_len,
									 char *buf,
									 short *pos,
									 short limit)
{
	// One extra byte tells an exact fit from a truncated value
	size_t size = limit - *pos + 2;
	char *storage = handle->work_buffer, *value;
	BOOL ok = TRUE;

	if (name_len + 1 + size > sizeof(handle->work_buffer) && !(storage = AllocVec(name_len + 1 + size, 0)))
		return FALSE;
	memcpy(storage, name, name_len);
	storage[name_len] = 0;
	value = storage + name_len + 1;
	if (GetVar(storage, value, size, 0) > 0)
		ok = function_append_text(buf, pos, limit, value);
	if (storage != handle->work_buffer)
		FreeVec(storage);
	return ok;
}

// Build a function string with arguments and everything
int function_build_instruction(FunctionHandle *handle,
							   InstructionParsed *ins,
							   unsigned char *instruction,
							   char *function_buf)
{
	return function_expand_instruction(handle, ins, instruction, function_buf, 0);
}

static int function_expand_instruction(FunctionHandle *handle,
									   InstructionParsed *ins,
									   unsigned char *instruction,
									   char *function_buf,
									   SelectionSuffix *suffix)
{
	short quote_extra = 0;
	short pos, func_pos = 0, func_len;
	Lister *source, *dest;
	PathNode *source_path_node, *dest_path_node;
	FunctionEntry *entry = 0;
	short len, cont_flag = PARSE_END, max_len, limit;
	int added;
	UBYTE ch;
	BOOL okay, more_dest = FALSE;
	BOOL quote_flag = 0, wb_func = 0;
	char *expanded_tail = 0;

	if (suffix)
	{
		func_pos = strlen(function_buf);
		quote_flag = suffix->quote;
	}
	else
		function_buf[0] = 0;

	// Workbench instruction?
	if (ins && ins->type == INST_WORKBENCH)
		wb_func = 1;

	// If quoting filenames, this is a convenient way to know about it
	if (!(handle->func_parameters.flags & FUNCF_NO_QUOTES))
		quote_extra = 2;

	// Get instruction pointer
	if (!instruction && ins)
		instruction = ins->string;

	// Is there actually anything to parse?
	if (!ins || !instruction || (!*instruction && !suffix))
		return PARSE_INVALID;

	// Only do once?
	if (!suffix && *instruction == '#')
		++instruction;

	// Length of the compiled instruction
	func_len = strlen(instruction);

	limit = handle->command_line_length;

	// Get current paths
	if (!(source_path_node = function_path_current(&handle->source_paths)) || !(source = source_path_node->lister))
	{
		if (!(source = handle->source_lister))
			source = handle->saved_source_lister;
	}
	if (!(dest_path_node = function_path_current(&handle->dest_paths)) || !(dest = dest_path_node->lister))
		dest = handle->dest_lister;

	// Go through parsed function string
	for (pos = 0; pos < func_len; pos++)
	{
		char *path_str = 0;
		BOOL abort = 0;
		short quote_value;

		// Get character
		ch = instruction[pos];

		// Requesters and selections execute only in the normal walk.
		if (function_preview_skip(suffix, instruction, func_len, &pos))
			continue;

		// Look at character
		switch (ch)
		{
		// Strip suffix
		case FUNC_STRIP_SUFFIX: {
			short cp, quote = 0;

			// Go backwards through string
			for (cp = func_pos; cp >= 0; cp--)
			{
				// Quote?
				if (function_buf[cp] == '\"')
				{
					// Break on second quote
					if (quote)
						break;
					quote = 1;
				}

				// Break on space
				else if (function_buf[cp] == ' ')
					break;

				// Stop on dot
				else if (function_buf[cp] == '.')
				{
					// Terminate string here; need quote?
					if (quote)
						function_buf[cp++] = '\"';

					// End string
					function_buf[cp] = 0;
					func_pos = cp;
					break;
				}
			}
		}
		break;

		// Single pathname
		case FUNC_ONE_PATH_NO_UNSELECT:
		case FUNC_ONE_PATH:
			path_str = handle->source_path;

		// Single filename
		case FUNC_ONE_FILE_NO_UNSELECT:
		case FUNC_ONE_FILE:

			// Quotes?
			if (pos + 1 >= func_len)
				return PARSE_INVALID;
			quote_value = function_code_quotes(instruction[++pos], quote_extra);

			// Get next entry to use
			if ((entry = function_get_entry(handle)))
			{
				// Are quotes ok?
				if (!function_open_quote(function_buf, &func_pos, limit, &quote_flag, quote_value))
					goto too_long;

				// Add name to string
				if ((added = function_add_filename(function_buf,
												   limit,
												   (entry->type != ENTRY_DEVICE) ? path_str : 0,
												   entry->name,
												   1,
												   (wb_func && entry->type > ENTRY_DEVICE))) < 0)
					goto too_long;
				func_pos += added;

				// Store name
				strcpy(handle->last_filename, handle->source_path);
				AddPart(handle->last_filename, entry->name, 512);

				// Reload this file?
				if (handle->func_parameters.flags & FUNCF_RELOAD_FILES && entry->entry &&
					!(entry->flags & FUNCENTF_ICON_ACTION))
				{
					// Add for reload
					function_filechange_reloadfile(handle, handle->source_path, entry->name, FFLF_DEFERRED);
				}

				// Say we're done with this entry
				if (ch == FUNC_ONE_PATH_NO_UNSELECT || ch == FUNC_ONE_FILE_NO_UNSELECT)
					entry->flags |= FUNCENTF_NO_UNSELECT;
				function_end_entry(handle, entry, 1);
				// This item may have consumed the last name left by an earlier group.
				if (cont_flag == PARSE_MORE_FILES && !more_dest && !function_current_entry(handle))
					cont_flag = PARSE_OK;
			}

			// No entries, and must have them?
			else if (ins->flags & FUNCF_NEED_ENTRIES)
				return PARSE_INVALID;
			break;

		// Last pathname
		case FUNC_LAST_PATH:
		case FUNC_LAST_FILE:

			// Quotes?
			if (pos + 1 >= func_len)
				return PARSE_INVALID;
			quote_value = function_code_quotes(instruction[++pos], quote_extra);

			// Are quotes ok?
			if (!function_open_quote(function_buf, &func_pos, limit, &quote_flag, quote_value))
				goto too_long;

			// Add filename (the name of the last file alone stays relative)
			if ((added = function_add_filename(function_buf,
											   limit,
											   (ch == FUNC_LAST_PATH) ? (char *)handle->last_filename : 0,
											   (ch == FUNC_LAST_PATH) ? 0 : (char *)FilePart(handle->last_filename),
											   1,
											   (wb_func && entry && entry->type > ENTRY_DEVICE))) < 0)
				goto too_long;
			func_pos += added;
			break;

		// All selected paths
		case FUNC_ALL_PATHS:
			path_str = handle->source_path;

		// All selected files
		case FUNC_ALL_FILES:

			// Quotes?
			if (pos + 1 >= func_len)
				return PARSE_INVALID;
			quote_value = function_code_quotes(instruction[++pos], quote_extra);

			// Don't have cont flag set?
			if (cont_flag)
				break;

			// Get length of function string
			len = strlen(function_buf);

			max_len = limit;
			okay = 0;
			while ((entry = function_get_entry(handle)))
			{
				if (okay)
				{
					// Add space
					if (len >= max_len)
						break;
					function_buf[len++] = ' ';
					function_buf[len] = 0;
				}

				// Add name to function
				if ((added = function_add_filename(function_buf,
												   max_len,
												   (entry->type != ENTRY_DEVICE) ? path_str : 0,
												   entry->name,
												   (quote_value) ? 0 : FUNCF_NO_QUOTES,
												   (wb_func && entry->type > ENTRY_DEVICE))) < 0)
				{
					// Defer this name to the next line if the current group has an entry.
					if (okay)
						function_buf[--len] = 0;
					else
						goto too_long;
					break;
				}
				if (!okay)
				{
					int result = function_selection_limit(
						handle, ins, instruction + pos + 1, function_buf, quote_flag, FALSE, &max_len, &expanded_tail);
					if (result != PARSE_OK)
						return result;
				}
				len += added;
				okay = TRUE;

				// Reload file?
				if (handle->func_parameters.flags & FUNCF_RELOAD_FILES && entry->entry &&
					!(entry->flags & FUNCENTF_ICON_ACTION))
				{
					// Add for reload
					function_filechange_reloadfile(handle, handle->source_path, entry->name, FFLF_DEFERRED);
				}

				// Done with this entry
				function_end_entry(handle, entry, 1);
			}

			// Get current length of function
			func_pos = strlen(function_buf);

			// More to do?
			if (entry)
			{
				cont_flag = PARSE_MORE_FILES;
				more_dest = FALSE;
			}

			// Outafiles
			else if (!okay)
			{
				// No entries, and must have them?
				if (ins->flags & FUNCF_NEED_ENTRIES)
				{
					cont_flag = PARSE_INVALID;
					abort = 1;
				}
			}
			break;

		// Single destination pathname
		case FUNC_DEST_ONE_PATH:
			path_str = handle->dest_path;

		// Single destination filename
		case FUNC_DEST_ONE_FILE:

			// Quotes?
			if (pos + 1 >= func_len)
				return PARSE_INVALID;
			quote_value = function_code_quotes(instruction[++pos], quote_extra);

			// Make sure destination entries are available
			function_prepare_dest_entries(handle, &dest_path_node, ins);

			// Get next destination entry to use
			if ((entry = function_get_dest_entry(handle)))
			{
				// Are quotes ok?
				if (!function_open_quote(function_buf, &func_pos, limit, &quote_flag, quote_value))
					goto too_long;

				// Add name to string
				if ((added = function_add_filename(
						 function_buf, limit, (entry->type != ENTRY_DEVICE) ? path_str : 0, entry->name, 1, 0)) < 0)
					goto too_long;
				func_pos += added;

				// Store name
				strcpy(handle->dest_last_filename, handle->dest_path);
				AddPart(handle->dest_last_filename, entry->name, 512);

				// Say we're done with this entry
				function_end_dest_entry(handle, entry);
				if (cont_flag == PARSE_MORE_FILES && more_dest && !function_current_dest_entry(handle))
					cont_flag = PARSE_OK;
			}

			// No destination entries, and must have them?
			else if (ins->flags & FUNCF_NEED_DEST_ENTRIES)
				return PARSE_INVALID;
			break;

		// Last destination pathname
		case FUNC_DEST_LAST_PATH:
		case FUNC_DEST_LAST_FILE:

			// Quotes?
			if (pos + 1 >= func_len)
				return PARSE_INVALID;
			quote_value = function_code_quotes(instruction[++pos], quote_extra);

			// Are quotes ok?
			if (!function_open_quote(function_buf, &func_pos, limit, &quote_flag, quote_value))
				goto too_long;

			// Add filename
			if (handle->dest_last_filename[0])
			{
				if ((added = function_add_filename(
						 function_buf,
						 limit,
						 (ch == FUNC_DEST_LAST_PATH) ? (char *)handle->dest_last_filename : 0,
						 (ch == FUNC_DEST_LAST_PATH) ? 0 : (char *)FilePart(handle->dest_last_filename),
						 1,
						 0)) < 0)
					goto too_long;
				func_pos += added;
			}
			break;

		// All selected destination paths
		case FUNC_DEST_ALL_PATHS:
			path_str = handle->dest_path;

		// All selected destination files
		case FUNC_DEST_ALL_FILES:

			// Quotes?
			if (pos + 1 >= func_len)
				return PARSE_INVALID;
			quote_value = function_code_quotes(instruction[++pos], quote_extra);

			// Don't have cont flag set?
			if (cont_flag)
				break;

			// Make sure destination entries are available
			function_prepare_dest_entries(handle, &dest_path_node, ins);

			// Get length of function string
			len = strlen(function_buf);

			max_len = limit;
			okay = 0;
			while ((entry = function_get_dest_entry(handle)))
			{
				if (okay)
				{
					// Add space
					if (len >= max_len)
						break;
					function_buf[len++] = ' ';
					function_buf[len] = 0;
				}

				// Add name to function
				if ((added = function_add_filename(function_buf,
												   max_len,
												   (entry->type != ENTRY_DEVICE) ? path_str : 0,
												   entry->name,
												   (quote_value) ? 0 : FUNCF_NO_QUOTES,
												   0)) < 0)
				{
					// Defer this name to the next line if the current group has an entry.
					if (okay)
						function_buf[--len] = 0;
					else
						goto too_long;
					break;
				}
				if (!okay)
				{
					int result = function_selection_limit(
						handle, ins, instruction + pos + 1, function_buf, quote_flag, TRUE, &max_len, &expanded_tail);
					if (result != PARSE_OK)
						return result;
				}
				len += added;
				okay = TRUE;

				// Done with this destination entry
				function_end_dest_entry(handle, entry);
			}

			// Get current length of function
			func_pos = strlen(function_buf);

			// More to do?
			if (entry)
			{
				cont_flag = PARSE_MORE_FILES;
				more_dest = TRUE;
			}

			// Outafiles
			else if (!okay)
			{
				// No destination entries, and must have them?
				if (ins->flags & FUNCF_NEED_DEST_ENTRIES)
				{
					cont_flag = PARSE_INVALID;
					abort = 1;
				}
			}
			break;

		// Source directory
		case FUNC_SOURCE:

			// Are quotes ok?
			if (!function_open_quote(function_buf, &func_pos, limit, &quote_flag, quote_extra))
				goto too_long;

			// Add on path to function
			if (!function_append_text(function_buf, &func_pos, limit, handle->source_path))
				goto too_long;
			break;

		// Destination directory
		case FUNC_DEST:

			// Are quotes ok?
			if (!function_open_quote(function_buf, &func_pos, limit, &quote_flag, quote_extra))
				goto too_long;

			// Add on path to function
			if (!function_append_text(function_buf, &func_pos, limit, handle->dest_path))
				goto too_long;
			break;

		// Query info
		case FUNC_QUERY_INFO: {
			char *query_data = 0;
			char buf[32];

			// Look at next character
			switch (instruction[++pos])
			{
			// Public screen name
			case 's':
				query_data = get_our_pubscreen();
				break;

			// ARexx port name
			case 'p':
				query_data = GUI->rexx_port_name;
				break;

			// Source lister
			case 'l':
				lsprintf(buf, "%lu", (unsigned long)(IPTR)source);
				query_data = buf;
				break;

			// Source lister process
			case 'L':
				lsprintf(buf, "%lx", (unsigned long)(IPTR)((source) ? source->ipc->proc : 0));
				query_data = buf;
				break;

			// Destination lister
			case 'd':
				lsprintf(buf, "%lu", (unsigned long)(IPTR)dest);
				query_data = buf;
				break;

			// Destination lister process
			case 'D':
				lsprintf(buf, "%lx", (unsigned long)(IPTR)((dest) ? dest->ipc->proc : 0));
				query_data = buf;
				break;

			// Argument
			case 'a':
				if (handle->args)
				{
					struct ArgArrayEntry *entry;

					// Get first entry
					entry = (struct ArgArrayEntry *)handle->args->aa_List.mlh_Head;

					// Get data
					if (entry->ae_Node.mln_Succ)
						query_data = entry->ae_String;
				}
				break;
			}

			// Valid data? Add on to function
			if (query_data)
			{
				if (!function_append_text(function_buf, &func_pos, limit, query_data))
					goto too_long;
			}
		}
		break;

		// Environment variable
		case FUNC_VARIABLE: {
			short name = ++pos;

			// Find the end of the variable name
			while (pos < func_len && instruction[pos] != FUNC_END_ARG)
				++pos;
			if (!function_append_variable(handle, instruction + name, pos - name, function_buf, &func_pos, limit))
				goto too_long;
		}
		break;

		// Request arguments
		case FUNC_REQUESTER: {
			short ret;

			// Handle requester
			ret = func_requester(handle, instruction, function_buf, limit + 1, func_len, &pos);

			// Aborted?
			if (ret == -1)
			{
				cont_flag = PARSE_ABORT;
				abort = 1;
			}

			// Update position
			else
				func_pos += ret;
		}
		break;

		// Store in buffer
		default:

			// Is this a space, with an outstanding quote flag?
			if (ch == ' ' && quote_flag)
			{
				// Add an end quote and the following space.
				if (limit - func_pos < 2)
					goto too_long;
				function_buf[func_pos++] = '\"';
				quote_flag = 0;
			}
			if (func_pos == limit)
				goto too_long;
			function_buf[func_pos++] = ch;
			function_buf[func_pos] = 0;
			break;
		}

		if (expanded_tail)
		{
			strcpy(function_buf + func_pos, expanded_tail);
			func_pos += strlen(expanded_tail);
			FreeVec(expanded_tail);
			quote_flag = FALSE;
			pos = func_len;
			break;
		}

		// Break out?
		if (abort)
			break;
	}

	if (cont_flag < PARSE_OK)
		return cont_flag;
	if (pos < func_len || (quote_flag && func_pos == limit))
		goto too_long;
	if (quote_flag)
	{
		function_buf[func_pos++] = '"';
		function_buf[func_pos] = 0;
	}
	return cont_flag;

too_long:
	function_buf[0] = 0;
	function_error_text(handle, ERROR_LINE_TOO_LONG);
	DisplayBeep(GUI->screen_pointer);
	return PARSE_ABORT;
}

// Build the "default value" for a requester
void function_build_default(FunctionHandle *handle, char *def_string, char *buffer)
{
	short len, str_pos, buf_pos;

	// Get length of string
	len = strlen(def_string);

	// Go through string until end or buffer is full
	for (str_pos = 0, buf_pos = 0; str_pos < len && buf_pos < 511; str_pos++)
	{
		// [] sequence?
		if (str_pos + 2 < len && def_string[str_pos] == '[' && def_string[str_pos + 2] == ']')
		{
			BOOL valid = 1;
			char *ptr;

			// Look at code
			switch (def_string[str_pos + 1])
			{
			// Pathname
			case 'f':
				stccpy(&buffer[buf_pos], handle->last_filename, 512 - buf_pos);
				break;

			// Filename
			case 'o':
				if ((ptr = FilePart(handle->last_filename)))
					stccpy(&buffer[buf_pos], ptr, 512 - buf_pos);
				break;

			// Source
			case 's':
				stccpy(&buffer[buf_pos], handle->source_path, 512 - buf_pos);
				break;

			// Destination
			case 'd':
				stccpy(&buffer[buf_pos], handle->dest_path, 512 - buf_pos);
				break;

			// Other
			default:
				valid = 0;
				break;
			}

			// Valid sequence?
			if (valid)
			{
				buf_pos = strlen(buffer);
				str_pos += 2;
				continue;
			}
		}

		// Copy character to buffer
		buffer[buf_pos++] = def_string[str_pos];
	}

	// Null-terminate buffer
	buffer[buf_pos] = 0;
}

// See if ReadArgs arguments need parsing
BOOL function_parse_arguments(FunctionHandle *handle, InstructionParsed *ins)
{
	char *ptr, *buf;
	short arg, limit;
	BOOL valid = TRUE;

	// Got argumnts and a template key?
	if (!ins->funcargs || !ins->command->template_key)
		return TRUE;

	// Already done this?
	if (ins->funcargs->FA_DoneArgs)
		return TRUE;

	// Get cll limit
	limit = handle->command_line_length;

	// Allocate buffer
	if (!(buf = AllocVec(limit + 2, 0)))
		return FALSE;

	// Go through template
	for (ptr = ins->command->template_key; *ptr; ptr++)
	{
		// String argument?
		if (*ptr == FUNCKEY_FILE || *ptr == FUNCKEY_FILENO || *ptr == FUNCKEY_SOURCE || *ptr == FUNCKEY_DIR ||
			*ptr == FUNCKEY_ARG)
		{
			// Move to next character
			++ptr;

			// Get argument number
			arg = atoi(ptr);

			// Skip number
			while (isdigit(*(ptr + 1)))
				++ptr;

			// Got a string for this argument?
			if (ins->funcargs->FA_ArgArray[arg])
			{
				ULONG old_flags;
				int result;

				// Parse a single ReadArgs value without adding command-line quotes.
				old_flags = handle->func_parameters.flags;
				handle->func_parameters.flags |= FUNCF_NO_QUOTES;
				result = function_build_instruction(handle, ins, (unsigned char *)ins->funcargs->FA_ArgArray[arg], buf);
				handle->func_parameters.flags = old_flags;
				if (result == PARSE_ABORT)
				{
					valid = FALSE;
					break;
				}

				// Has it changed?
				if (strcmp((char *)ins->funcargs->FA_ArgArray[arg], buf))
				{
					// Allocate copy
					if (!(ins->funcargs->FA_Arguments[arg] = (IPTR)AllocVec(strlen(buf) + 1, 0)))
					{
						valid = FALSE;
						break;
					}
					strcpy((char *)ins->funcargs->FA_Arguments[arg], buf);
				}
			}
		}
	}

	// Free buffer
	FreeVec(buf);
	ins->funcargs->FA_DoneArgs = valid;
	return valid;
}

// Append an argument to the function string. Returns its length, or -1 with the
// function aborted if the line gets too long
static short function_append_argument(FunctionHandle *handle, char *buf, int max_len, const char *text)
{
	size_t length = strlen(text);

	if (strlen(buf) + length < (size_t)max_len)
	{
		strcat(buf, text);
		return length;
	}
	function_error_text(handle, ERROR_LINE_TOO_LONG);
	function_abort(handle);
	return -1;
}

// Copy the choice of a file requester; FALSE if it does not fit
static BOOL function_requester_path(struct FileRequester *req, char *path, ULONG size)
{
	if (!req->fr_Drawer || !req->fr_File || strlen(req->fr_Drawer) >= size)
		return FALSE;
	strcpy(path, req->fr_Drawer);
	return (BOOL)AddPart(path, req->fr_File, size);
}

// Handle requesters
short func_requester(FunctionHandle *handle,
					 unsigned char *instruction,
					 char *buf,
					 int max_len,
					 short func_len,
					 short *position)
{
	short func_pos;
	short pos;

	// Get position
	pos = *position;

	// Use an existing argument?
	if ((handle->func_iterations > 0 || handle->inst_flags & INSTF_REPEAT) && handle->func_current_arg &&
		handle->func_current_arg->ln_Succ)
	{
		// Add argument to function string
		func_pos = function_append_argument(handle, buf, max_len, handle->func_current_arg->ln_Name);

		// Get next argument
		handle->func_current_arg = handle->func_current_arg->ln_Succ;

		// Skip through parse string to end of argument entry
		for (++pos; pos < func_len && instruction[pos] != FUNC_END_ARG; pos++)
			;
	}

	// Otherwise, prompt for an argument
	else
	{
		char *default_val, *req_title, *temp_buffer;
		BOOL def_flag = 0;
		short arg_pos = 0;
		char type;
		short ret = 0;

		// Initialise buffer pointers
		default_val = handle->work_buffer;
		*default_val = 0;
		req_title = handle->work_buffer + 256;
		*req_title = 0;
		temp_buffer = handle->work_buffer + 512;
		*temp_buffer = 0;

		// Get requester type
		type = instruction[++pos];

		// Go through parse string to get title and default value
		for (++pos; pos < func_len && instruction[pos] != FUNC_END_ARG; pos++)
		{
			// Defining title?
			if (!def_flag)
			{
				// Colon marks the end of the title
				if (instruction[pos] == ':')
				{
					def_flag = 1;
					arg_pos = 0;
				}

				// Otherwise store in title buffer
				else if (arg_pos < 79)
				{
					req_title[arg_pos++] = instruction[pos];
					req_title[arg_pos] = 0;
				}
			}

			// Default value
			else if (arg_pos < 255)
			{
				default_val[arg_pos++] = instruction[pos];
				default_val[arg_pos] = 0;
			}
		}

		// If no valid title, get default title
		if (!req_title[0])
		{
			strcpy(req_title,
				   GetString(&locale,
							 (type == 'f') ? MSG_SELECT_FILE
										   : ((type == 'd') ? MSG_SELECT_DIR
															: ((type == 'F') ? MSG_ENTER_FILE : MSG_ENTER_ARGUMENTS))));
		}

		// If default value supplied, build default string
		if (def_flag)
		{
			function_build_default(handle, default_val, temp_buffer);
		}

		// String requester?
		if (type == 's' || type == 'S')
		{
			// Put up requester
			ret = function_request(handle,
								   req_title,
								   (type == 's') ? SRF_BUFFER : SRF_BUFFER | SRF_SECURE,
								   temp_buffer,
								   256,
								   GetString(&locale, MSG_OKAY),
								   GetString(&locale, MSG_CANCEL),
								   0);
		}

		// File requester?
		else if (type == 'f' || type == 'F' || type == 'd')
		{
			char *file;
			ULONG flags;

			// Get file pointer
			if ((file = FilePart(temp_buffer)))
			{
				// Copy file
				stccpy(default_val, file, 256);
				*file = 0;
			}
			else
				*default_val = 0;

			// Get flags
			flags = FRF_PRIVATEIDCMP;
			if (type == 'F')
				flags |= FRF_DOSAVEMODE;

			// Set coordinates
			*((struct IBox *)&handle->filereq->fr_LeftEdge) = handle->coords;

			// Put up requester
			if ((ret = AslRequestTags(handle->filereq,
									  ASLFR_Screen,
									  GUI->screen_pointer,
									  ASLFR_TitleText,
									  req_title,
									  ASLFR_InitialFile,
									  default_val,
									  ASLFR_InitialDrawer,
									  temp_buffer,
									  ASLFR_Flags1,
									  flags,
									  ASLFR_Flags2,
									  (type == 'd') ? FRF_DRAWERSONLY : 0,
									  TAG_END)))
				ret = function_requester_path(handle->filereq, temp_buffer, 256);

			// Save coordinates
			handle->coords = *((struct IBox *)&handle->filereq->fr_LeftEdge);
		}

		// Cancelled?
		if (!ret)
		{
			function_abort(handle);
			func_pos = -1;
		}

		// Store argument in list
		else
		{
			struct Node *node;

			// Create new node
			if ((node = AllocMemH(handle->memory, sizeof(struct Node) + strlen(temp_buffer) + 1)))
			{
				// Fill in argument value
				node->ln_Name = (char *)(node + 1);
				strcpy(node->ln_Name, temp_buffer);

				// Add to argument list
				AddTail(&handle->func_arguments, node);
			}

			// Add argument to function string
			func_pos = function_append_argument(handle, buf, max_len, temp_buffer);
		}
	}

	// Save position
	*position = pos;

	return func_pos;
}
