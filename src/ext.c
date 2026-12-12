/*
**      symbol-tidy -- Symbol tidier
**      src/ext.c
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
**      along with this program.  If not, see <http
*/

/**
 * @file
 * Defines a data structure and function for source filename extensions and
 * languages.
 */

// local
#include "pjl_config.h"                 /* must go first */
#include "ext.h"
#include "util.h"

/// @cond DOXYGEN_IGNORE

// libclang
#include <clang-c/Index.h>

// standard
#include <assert.h>
#include <stddef.h>
#include <strings.h>

/// @endcond

/**
 * @addtogroup tidy-ext-group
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

////////// extern functions ///////////////////////////////////////////////////

enum CXLanguageKind lang_parse_ext( char const *ext ) {
  assert( ext != NULL );

  static ext_lang const EXT_MAP[] = {
    { "c",   CXLanguage_C         },
    { "c++", CXLanguage_CPlusPlus },
    { "cc",  CXLanguage_CPlusPlus },
    { "cp",  CXLanguage_CPlusPlus },
    { "cpp", CXLanguage_CPlusPlus },
    { "cxx", CXLanguage_CPlusPlus },
  };

  FOREACH_ARRAY_ELEMENT( ext_lang, map, EXT_MAP ) {
    if ( strcasecmp( ext, map->ext ) == 0 )
      return map->lang;
  } // for

  return CXLanguage_Invalid;
}

///////////////////////////////////////////////////////////////////////////////

/** @} */

/* vim:set et sw=2 ts=2: */
