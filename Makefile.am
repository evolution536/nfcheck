AUTOMAKE_OPTIONS = foreign

CXXFLAGS = -Wall -std=c++20 -O3 -g

bin_PROGRAMS = nfcheck
nfcheck_SOURCES = lzo/include/lzoconf.h lzo/include/lzo1x.h nfcheck.cpp nffile.h
nfcheck_LDFLAGS = -llzo2
