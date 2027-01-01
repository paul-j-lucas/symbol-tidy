/*
**      symbol-tidy -- Symbol tidier
**      src/lang.c
**
**      Copyright (C) 2026-2027  Paul J. Lucas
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
**      along with this program.  If not, see <http
*/

/**
 * @file
 * Defines a data structure and function for source filename extensions and
 * languages.
 */

// local
#include "pjl_config.h"                 /* must go first */
#include "lang.h"
#include "util.h"

/// @cond DOXYGEN_IGNORE

// libclang
#include <clang-c/Index.h>

// standard
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <strings.h>

/// @endcond

/**
 * @addtogroup tidy-lang-group
 * @{
 */

////////// typedefs ///////////////////////////////////////////////////////////

typedef struct ext_lang ext_lang;

////////// structs ////////////////////////////////////////////////////////////

/**
 * A source file extension and the language it corresponds to.
 */
struct ext_lang {
  char const           *ext;            ///< Name: `"c"`, `"c++"`, or `"none"`.
  enum CXLanguageKind   lang;           ///< Language for \ref ext.
};

////////// local constants ////////////////////////////////////////////////////

/**
 * Array of common C/C++ filename extensions.
 */
static ext_lang const EXT_MAP[] = {
  { "c",   CXLanguage_C         },
  { "c++", CXLanguage_CPlusPlus },
  { "cc",  CXLanguage_CPlusPlus },
  { "cp",  CXLanguage_CPlusPlus },
  { "cpp", CXLanguage_CPlusPlus },
  { "cxx", CXLanguage_CPlusPlus },
};

////////// extern functions ///////////////////////////////////////////////////

enum CXLanguageKind lang_from_ext( char const *ext ) {
  assert( ext != NULL );

  FOREACH_ARRAY_ELEMENT( ext_lang, map, EXT_MAP ) {
    if ( strcasecmp( ext, map->ext ) == 0 )
      return map->lang;
  } // for

  return CXLanguage_Invalid;
}

bool lang_name_parse( char const *name, enum CXLanguageKind *rv_lang ) {
  assert( name != NULL );
  assert( rv_lang != NULL );

  static char const *const LANG_NAMES[] = { "c", "c++", "none" };

  FOREACH_ARRAY_ELEMENT( char const*, pname, LANG_NAMES ) {
    if ( strcmp( name, *pname ) != 0 )
      continue;
    switch ( (*pname)[1] ) {
      case '\0': *rv_lang = CXLanguage_C;         break;
      case '+' : *rv_lang = CXLanguage_CPlusPlus; break;
      case 'o' : *rv_lang = CXLanguage_Invalid;   break;
      default  : UNEXPECTED_INT_VALUE( (*pname)[1] );
    } // switch
    return true;
  } // for

  return false;
}

///////////////////////////////////////////////////////////////////////////////

/** @} */

/* vim:set et sw=2 ts=2: */
