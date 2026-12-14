# nfcheck

nfdump and nfcapd have a nice and efficient storage format for Netflow data. Furthermore, nfdump can filter, aggregate and do all kinds of nice operations.
So far I found that operations like counting the number of unique IP addresses grouped by source or destination IP requires one to let nfdump export all flow
records to another file format and script the counting externally. This introduces a lot of overhead in disk space, memory and processing time. Therefore, I
created the brief tool `nfcheck` to implement unique IP address counting directly on the nfdump input files. This way, we can do this type of counting very rapidly.

## Installing

We need a few libraries to support Boost C++ components and decompression on nfdump files. Furthermore, we need autoconf and automake to install nfcheck.

```
apt-get automake autoconf g++ install liblzo2-dev liblz4-dev libboost-dev
```

Then, execute the following commands to build and install nfdumpeditor.

```
./autogen.sh
./configure
make
make install
```

## Usage

```bash
nfcheck - for testing, unique counting and grouping
Author: Gijs Rijnders

-h,--help       Print this help summary
-r,--read       Specify path where to read nfdump files recursively
-c,--count      Specify count mode (dstcount/src)
-o,--output     Specify output format (json,csv) defaults to csv

Example: nfcheck -r <nf_file_or_dir> -c dstcount/src -o json
```

## Operations

So far the tool is a PoC and implements only one counting mode, namely the one I needed for a specific project. It allows us to count the number of unique destination IP
addresses grouped by source address.

### Count number of destinations by source

```bash
nfcheck -r <dir_or_file> -c dstcount/src -o csv
```

Will output the records in CSV. Using `-o json` will output in JSON format, which could be better machine parseable in some cases.
