##
#	symbol-tidy -- Symbol tidier
#	test/Makefile.am
#
#	Copyright (C) 2026-2027  Paul J. Lucas
#
#	This program is free software: you can redistribute it and/or modify
#	it under the terms of the GNU General Public License as published by
#	the Free Software Foundation, either version 3 of the License, or
#	(at your option) any later version.
#
#	This program is distributed in the hope that it will be useful,
#	but WITHOUT ANY WARRANTY; without even the implied warranty of
#	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
#	GNU General Public License for more details.
#
#	You should have received a copy of the GNU General Public License
#	along with this program.  If not, see <http://www.gnu.org/licenses/>.
##

# Suppress printing of "--- target ---" when -j is given to BSD's make.
.MAKE.JOB.PREFIX=

AUTOMAKE_OPTIONS = 1.12			# needed for TEST_LOG_DRIVER

###############################################################################

# C tests
TESTS=	tests/anon-class.test \
	tests/block-scope.test \
	tests/enum.test \
	tests/extern-another.test \
	tests/extern-macro.test \
	tests/extern-var-def.test \
	tests/func-typedef.test \
	tests/fwd_dec.test \
	tests/labels.test \
	tests/macro_get_params.test \
	tests/macro-param.test \
	tests/macro-root.test \
	tests/macro-twice-1.test \
	tests/macro-twice-2.test \
	tests/main-static.test \
	tests/main-tag.test \
	tests/maybe_unused.test \
	tests/redundant.test \
	tests/root-in-if.test \
	tests/source_cpp_visit.test \
	tests/undefined.test

# Command-line option tests.
TESTS+=	tests/cli-compiler-no-exists.test \
	tests/cli-compiler-no-include-end.test \
	tests/cli-compiler-no-include-start.test \
	tests/cli-directory-error.test \
	tests/cli-error-always.test \
	tests/cli-help.test \
	tests/cli-ignore.test \
	tests/cli-options.test \
	tests/cli-options-error.test \
	tests/cli-usage.test \
	tests/libclang-error.test

# Configuration file tests.
TESTS+=	tests/config-bad-semantics-1.test \
	tests/config-bad-semantics-2.test \
	tests/config-bad-semantics-3.test \
	tests/config-bad-semantics-4.test \
	tests/config-bad-toml.test \
	tests/config-ignore.test \
	tests/config-ignore-false.test \
	tests/config-ignore-paths.test \
	tests/config-ignore-symbols.test \
	tests/config-root-symbols-1.test \
	tests/config-root-symbols-2.test

# Error tests.
TESTS+=	tests/enoent.test \
	tests/error.test

# C++ tests.
TESTS+=	tests/adl-name-not-found.test \
	tests/auto_delete_pool.test \
	tests/constructors.test \
	tests/destructors.test \
	tests/encoded_char.test \
	tests/exception-unused.test \
	tests/exception-used.test \
	tests/exclude-class.test \
	tests/extern-indirectly.test \
	tests/friend.test \
	tests/func-template-1.test \
	tests/func-template-2.test \
	tests/functor.test \
	tests/ignore-cxx.test \
	tests/linkage-spec-namespace.test \
	tests/macros-scoped.test \
	tests/main-namespace.test \
	tests/mbr-by-name-implicit-inst.test \
	tests/mbr-by-name-partial-spec.test \
	tests/member_by_name.test \
	tests/new-delete.test \
	tests/ool-template-param.test \
	tests/operator-in-base.test \
	tests/overloaded.test \
	tests/range-for-1.test \
	tests/range-for-2.test \
	tests/std-exclude.test \
	tests/streambuf-overflow.test \
	tests/template-adl-unused.test \
	tests/template-adl.test \
	tests/template-bare-param.test \
	tests/template-constructors.test \
	tests/template-ctor-new.test \
	tests/template-non-type.test \
	tests/template-omanip.test \
	tests/type_ctors_param.test \
	tests/unique_ptr.test \
	tests/using.test

# Miscellaneous tests.
TESTS+=	tests/c-cxx-1.test \
	tests/c-cxx-2.test \
	tests/dup-source.test \
	tests/home.test \
	tests/xdg.test

###############################################################################

ABS_TOP_BUILDDIR =	$(abs_top_builddir)
EXTRA_DIST =		bin data expected tests
TEST_EXTENSIONS =	.test
TEST_LOG_DRIVER =	$(srcdir)/bin/run_test.sh
TOP_SRCDIR =		$(top_srcdir)
UPDATE_TEST =		$(srcdir)/bin/update_test.sh

AM_TESTS_ENVIRONMENT = TOP_SRCDIR=$(TOP_SRCDIR) ABS_TOP_BUILDDIR=$(ABS_TOP_BUILDDIR) ; export TOP_SRCDIR ABS_TOP_BUILDDIR ;

.PHONY: top-clean-coverage

top-clean-coverage:
if ENABLE_COVERAGE
	cd $(top_builddir) && $(MAKE) $(AM_MAKEFLAGS) clean-coverage
endif

dist-hook:
	cd $(distdir)/tests && rm -f *.log *.trs

update: top-clean-coverage
	@ls $(TESTS) | xargs -n255 -r \
	$(UPDATE_TEST) -B "$(ABS_TOP_BUILDDIR)" -s "$(TOP_SRCDIR)"

# vim:set noet sw=8 ts=8:
