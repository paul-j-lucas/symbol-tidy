/*
**      symbol-tidy -- Symbol tidier
**      src/macro.h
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

#ifndef tidy_macro_h
#define tidy_macro_h

/**
 * @file
 * Declares functions for dealing with macros.
 */

// local
#include "pjl_config.h"
#include "hash_table.h"
#include "symbol.h"

/// @cond DOXYGEN_IGNORE

// libclang
#include <clang-c/Index.h>

/// @endcond

/**
 * @defgroup tidy-macro-group Macros
 * Functions for dealing with macros.
 * @{
 */

////////// extern functions ///////////////////////////////////////////////////

/**
 * Adds a symbol for every parameter of a function-like macro that doesn't
 * appear in its replacement list.
 *
 * @note Macros having an empty replacement list are presumed to be intentional
 * stubs and so are not checked.
 *
 * @param tokens The tokens of the macro's definition.
 * @param token_count The number of \a tokens.
 * @param repl_idx The index into \a tokens of the first replacement token.
 * @param svd The symbols_visitor_data to use.  Its `curr_sym` must be the
 * macro's symbol.
 */
void macro_add_unused_params( CXToken const *tokens, unsigned token_count,
                              unsigned repl_idx, symbols_visitor_data *svd );

/**
 * Gets the names of all of a macro's parameters.
 *
 * @param tu The translation unit to use.
 * @param tokens The array of macro tokens.
 * @param token_count The length of \a tokens.
 * @param param_set The set to add the parameter names to.
 * @return Returns the index of the token one past the `)`.
 */
NODISCARD
unsigned macro_get_params( CXTranslationUnit tu, CXToken const tokens[static 2],
                           unsigned token_count, hash_table_t *param_set );

/**
 * For a macro, gets the cursor for the scoped symbol from \a tokens.
 *
 * @remarks This is a variant of tidy_Token_getScopedNameCursor(), but for a
 * macro that additionally takes \a param_set.
 *
 * @param tu The translation unit to use.
 * @param tokens The array of macro tokens.
 * @param token_count The length of \a tokens.
 * @param ptoken_idx A pointer to the current index within \a tokens.
 * @param param_set The set of macro parameter names.
 * @param lang The language of the source file being tidied.
 * @return Returns said cursor or the null cursor for none.
 *
 * @sa tidy_Token_getScopedNameCursor()
 */
NODISCARD
CXCursor macro_Token_getScopedNameCursor( CXTranslationUnit tu,
                                          CXToken const tokens[],
                                          unsigned token_count,
                                          unsigned *ptoken_idx,
                                          hash_table_t const *param_set,
                                          enum CXLanguageKind lang );

///////////////////////////////////////////////////////////////////////////////

/** @} */

#endif /* tidy_macro_h */
/* vim:set et sw=2 ts=2: */
