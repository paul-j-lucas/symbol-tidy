/*
**      symbol-tidy -- Symbol tidier
**      src/cfg.h
**
**      Copyright (C) 2026  Paul J. Lucas
**
**      This program is free software: you can redistribute it and/or modify
**      it under the terms of the GNU General Public License as published by
**      the Free Software Foundation, either version 3 of the License, or
**      (at your option) any later version.
**
**      This program is distributed in the hope that it will be useful,
**      but WITHOUT ANY WARRANTY; without even the implied warranty of
**      MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**      GNU General Public License for more details.
**
**      You should have received a copy of the GNU General Public License
**      along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#ifndef tidy_cfg_h
#define tidy_cfg_h

/**
 * @file
 * Declares functions for reading and querying a **symbol-tidy** configuration
 * file.
 */

// local
#include "pjl_config.h"
#include "bit_util.h"
#include "options.h"

/// @cond DOXYGEN_IGNORE

// standard
#include <stdbool.h>

/// @endcond

/**
 * @defgroup config-file-group Configuration File
 * Functions to read an **symbol-tidy** configuration file and look-up
 * information specified therein.
 * @{
 */

////////// extern functions ///////////////////////////////////////////////////

/**
 * Reads an **symbol-tidy** configuration file, if any.
 *
 * @note This function must be called at most once.
 */
void cfg_init( void );

/**
 * Gets whether \a path should be ignored.
 *
 * @param path The path to check.
 * @return Returns `true` only if \a path should be ignored.
 */
NODISCARD
bool cfg_path_is_ignored( char const *path );

/**
 * Gets what should be ignored for \a sym_name.
 *
 * @param sym_name The symbol name to check.
 * @param path The path containing \a sym_name.
 * @return Returns what should be ignored for \a sym_name.
 *
 * @sa cfg_symbol_is_ignored()
 */
NODISCARD
tidy_ignore cfg_symbol_get_ignored( char const *sym_name, char const *path );

/**
 * Gets whether \a sym_name should be ignored.
 *
 * @param ignore What \a sym_name should be ignored with respect to.
 * @param sym_name The symbol name to check.
 * @param path The path containing \a sym_name.
 * @return Returns `true` only if \a sym_name should be ignored with respect to
 * \a ignore and \a path.
 *
 * @sa cfg_symbol_get_ignored()
 */
NODISCARD
inline bool cfg_symbol_is_ignored( tidy_ignore ignore, char const *sym_name,
                                   char const *path ) {
  tidy_ignore const merged_ignore = cfg_symbol_get_ignored( sym_name, path );
  return is_0n_bit_only_in_set( ignore, merged_ignore );
}

/**
 * Gets whether \a sym_name is a root symbol.
 *
 * @param sym_name The symbol name to check.
 * @param path The path containing \a sym_name.
 * @return Returns `true` only if \a sym_name is a root symbol.
 */
NODISCARD
bool cfg_symbol_is_root( char const *sym_name, char const *path );

///////////////////////////////////////////////////////////////////////////////

/** @} */

#endif /* tidy_cfg_h */
/* vim:set et sw=2 ts=2: */
