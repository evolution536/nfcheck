#                                               -*- Autoconf -*-
# Process this file with autoconf to produce a configure script.

AC_PREREQ([2.69])
AC_INIT([nfcheck], [1.0], [bugs@example.com])
AM_INIT_AUTOMAKE
AC_CONFIG_SRCDIR([nfcheck.h])
AC_PREFIX_DEFAULT(/opt/nfcheck)

# Checks for programs.
AC_PROG_CXX
AC_PROG_CC
AC_C_CONST
AC_LANG([C++])
CXXFLAGS='-Wall -std=c++20 -O3'

# Checks for libraries.
AC_CHECK_HEADER([boost/unordered/unordered_flat_set.hpp], [], [AC_MSG_ERROR([Boost.Unordered flat containers not found (needs Boost >= 1.81). On Debian/Ubuntu: sudo apt-get install libboost-dev])])
AC_CHECK_HEADER([boost/unordered/unordered_flat_map.hpp], [], [AC_MSG_ERROR([Boost.Unordered flat containers not found (needs Boost >= 1.81). On Debian/Ubuntu: sudo apt-get install libboost-dev])])

# Checks for header files.
AC_CHECK_HEADERS([stdio.h vector string sstream iostream signal.h time.h stdint.h cstring lzo/lzoconf.h])

AC_CHECK_LIB([lzo2], [lzo1x_decompress], [], [AC_MSG_ERROR(could not find liblzo2, apt-get install liblzo2-dev)])
AC_CHECK_LIB([lz4], [LZ4_decompress_safe], [], [AC_MSG_ERROR(could not find liblz4, apt-get install liblz4-dev)])

# Checks for typedefs, structures, and compiler characteristics.
AC_CHECK_HEADER_STDBOOL

# Checks for library functions.
AC_CHECK_FUNCS([memcpy fopen fread fwrite localtime strftime mktime])

AC_OUTPUT(Makefile)
