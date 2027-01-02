# symbol-tidy

## Introduction

C or C++ compilers
can typically only warn you about redundant or unused symbols
in a single source file;
**symbol-tidy** (**Tidy**) is a command-line tool
that can warn you about such symbols
across **_all_** C or C++ source files
comprising an entire program or library,
specifically:

+ Unused symbols, specifically unused functions
  (including those with external linkage, i.e., _not_ `static`),
  labels, macros, parameters, types, and variables
  (also including those with external linkage).

+ Functions or variables with unneeded external linkage
  that could instead be declared `static`.

+ Redundant function declarations.

+ Unneeded function forward declarations.

+ Undefined symbols.

**symbol-tidy** has a companion
[**include-tidy**](https://github.com/paul-j-lucas/include-tidy/)
project.

## Dependencies

**Tidy** has the following dependencies:

+ [Libclang](https://clang.llvm.org/docs/LibClang.html)
  (typically installed as part of either a `clang`
  or `clang-devel`
  package,
  if not from source).

+ The [`llvm-config`](https://llvm.org/docs/CommandGuide/llvm-config.html)
  command
  (typically installed as part of either an `llvm`
  or `llvm-devel`
  package,
  if not from source).

+ The [clang](https://clang.llvm.org)
  or [gcc](https://gcc.gnu.org)
  compiler.

Although Clang and LLVM are often packaged seperately,
their versions increment in lockstep,
so you _should_ install the same version for both.

**Tidy** was written against version 21.x of Libclang.
(Hopefully, **Tidy** will continue to work with future versions.)
**Tidy** is known _not_ to work correctly
with version 18.
Nothing is known about either versions 19 or 20.

## Installation

The git repository contains only the necessary source code.
Things like `configure` are _derived_ sources and
[should not be included in repositories](http://stackoverflow.com/a/18732931).
If you have
[`autoconf`](https://www.gnu.org/software/autoconf/),
[`automake`](https://www.gnu.org/software/automake/),
and
[`m4`](https://www.gnu.org/software/m4/)
installed,
you can generate `configure` yourself by doing:

    ./bootstrap

Or you can download a
[released version](https://github.com/paul-j-lucas/symbol-tidy/releases)
that contains `configure`.
In either case,
then follow the generic installation instructions
given in `INSTALL`.

If you would like to generate the developer documentation,
you will also need
[Doxygen](http://www.doxygen.org/);
then do:

    make doc                            # or: make docs

Since **Tidy** uses
[Autotools](https://en.wikipedia.org/wiki/GNU_Autotools)
that is exclusively for Unix-like environments,
**Tidy**
(or any other software that uses Autotools)
will not compile
nor run
on native Windows.
If you're determined to run **Tidy** on Windows,
you might try one of
[Cygwin](https://www.cygwin.com),
[MinGW-64](https://www.mingw-w64.org),
or
[WSL](https://learn.microsoft.com/en-us/windows/wsl/).

## AI Use

The features,
architecture,
organization,
algorithms,
logic,
and
documentation
were designed
and written
by me.
AI was used selectively
to find bugs,
suggest fixes,
create some unit or coverage tests,
and write first drafts of some comments.
All AI-suggested changes
were reviewed,
modified to conform to code or style conventions,
or refactored to fit within the architecture,
and integrated manually.

**Paul J. Lucas**  
San Francisco Bay Area, California, USA  
28 December 2026
