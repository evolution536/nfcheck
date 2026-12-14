#include <sstream>
#include <vector>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <algorithm>
#include <boost/unordered/unordered_flat_set.hpp>
#include <boost/unordered/unordered_flat_map.hpp>
#include <arpa/inet.h>

#include "nffile.h"
#include "id.h"
#include "nfxV3.h"
#include "nfcheck.h"

// LZO compression includes to decompress/compress nfdump files.
#include <lzo/lzoconf.h>
#include <lzo/lzo1x.h>

// LZ4 compression includes for v3 nfdump files.
#include <lz4.h>

// To avoid rehashing too often.
#define EXPECTED_SRC_COUNT 32768

// ========================================================================================================================

enum class block_compression
{
	not_compressed = 0,
	lzo_compressed = 1,
	bz2_compressed = 2,
	lz4_compressed = 3,
	zstd_compressed = 4
};

static uint32_t decompress_block_lz4(const uint8_t* block, const uint32_t block_size, uint8_t** decompressed)
{
	// We don't know the decompressed size so the maximum compression ratio of LZ4 would be 255.
	*decompressed = new uint8_t[block_size * 255];
	int result = LZ4_decompress_safe((char*)block, (char*)*decompressed, block_size, block_size * 255);
	return (uint32_t)result;
}

static std::string ipv4_to_str(const uint32_t ipv4)
{
	return std::to_string((ipv4 >> 24) & 0xFF) + "." + std::to_string((ipv4 >> 16) & 0xFF) + "." + std::to_string((ipv4 >> 8) & 0xFF) + "." + std::to_string(ipv4 & 0xFF);
}

static void pareto_analysis(const boost::unordered_flat_map<uint32_t, boost::unordered_flat_set<uint32_t>>& uniq_by_addr, std::vector<std::pair<uint32_t, uint32_t>>& output)
{
	uint64_t total_flows = 0;
	std::vector<std::pair<uint32_t, uint32_t>> sorted_pairs;
	sorted_pairs.reserve(uniq_by_addr.size());

	// Iterate through the entire input set and copy distinct counts into vector for sorting.
	// Also accumulate the total counter for cutting off the right elements later.
	for (auto it = uniq_by_addr.begin(); it != uniq_by_addr.end(); it++)
	{
		sorted_pairs.push_back({ it->first, it->second.size() });
		total_flows += it->second.size();
	}

	// Sort the pairs by value.
	std::sort(sorted_pairs.begin(), sorted_pairs.end(), [](const std::pair<uint32_t, uint32_t>& a, const std::pair<uint32_t, uint32_t>& b) { return a.second > b.second; });

	// Perform the Pareto analysis, cut off all below 80% of flows starting from the top.
	uint64_t cutoff_counter = 0;
	const uint64_t cutoff_num_flows = (uint64_t)((double)total_flows * 0.8);
	for (const auto& kv : sorted_pairs)
	{
		// Store the next statistic in the output.
		output.push_back(kv);

		// Accumulate the next statistic and test where we stand.
		cutoff_counter += kv.second;
		if (cutoff_counter >= cutoff_num_flows) break;
	}
}

static bool parse_command_line_arguments(const int argc, char** argv, bool& help, std::string& read_path, std::string& count_mode, std::string& output_format)
{
	for (int i = 1; i < argc; ++i)
	{
		if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0)
		{
			help = true;
		}
		else if ((strcmp(argv[i], "-r") == 0 || strcmp(argv[i], "--read") == 0) && i + 1 < argc)
		{
			read_path = argv[++i];
		}
		else if ((strcmp(argv[i], "-c") == 0 || strcmp(argv[i], "--count") == 0) && i + 1 < argc)
		{
			count_mode = argv[++i];
		}
		else if ((strcmp(argv[i], "-o") == 0 || strcmp(argv[i], "--output") == 0) && i + 1 < argc)
		{
			output_format = argv[++i];
		}
	}

	return true;
}

static void print_help_summary()
{
	std::cout << "nfcheck - for testing, unique counting and grouping" << std::endl;
	std::cout << "Author: Gijs Rijnders" << std::endl << std::endl;
	std::cout << "-h,--help\tPrint this help summary" << std::endl;
	std::cout << "-r,--read\tSpecify path where to read nfdump files recursively" << std::endl;
	std::cout << "-c,--count\tSpecify count mode (dstcount/src)" << std::endl;
	std::cout << "-o,--output\tSpecify output format (json,csv) defaults to csv" << std::endl << std::endl;
	std::cout << "Example: nfcheck -r <nf_file_or_dir> -c dstcount/src -o json" << std::endl;
}

int main(int argc, char** argv)
{
	// Parse command line arguments first.
	bool help = false;
	std::string read_path;
	std::string count_mode;
	std::string output_format;
	if (!parse_command_line_arguments(argc, argv, help, read_path, count_mode, output_format))
	{
		std::cerr << "ERROR: Invalid arguments specified! Use --help for usage." << std::endl;
		return 1;
	}

	// Check if help is requested.
	if (help)
	{
		print_help_summary();
		return 0;
	}

	// Read path must be defined.
	if (read_path.empty()) return 0;

	// Output format must be set or we will default to CSV.
	if (output_format.empty())
	{
		std::cerr << "INFO: Output format not specified using -o, defaulting to csv." << std::endl;
		output_format = "csv";
	}

	// Begin processing; initialize counters and tables.
	uint32_t num_files_processed = 0;
	uint64_t num_flows_seen = 0;
	uint64_t bytes_read_from_disk = 0;
	boost::unordered_flat_map<uint32_t, boost::unordered_flat_set<uint32_t>> uniq_dst_by_src_v4;
	uniq_dst_by_src_v4.reserve(EXPECTED_SRC_COUNT);

	// Check whether input read path is a regular file. If so, do not recurse.
	std::vector<std::string> input_file_list;
	if (std::filesystem::is_regular_file(read_path))
	{
		// Store the single file inside the input file list.
		input_file_list.push_back(read_path);
	}
	else
	{
		// Iterate files inside the read path and fill the input file list.
		for (auto const& dir_entry : std::filesystem::recursive_directory_iterator(read_path))
		{
			// Must be an nfdump file based on the filename first.
			std::string next_filename = dir_entry.path().string();
			std::string stem = dir_entry.path().stem().string();
			if (stem.compare("nfcapd") == 0)
			{
				input_file_list.push_back(next_filename);
			}
		}
	}

	for (auto const& next_filename : input_file_list)
	{
		// Open the next file.
		std::ifstream nf_file(next_filename, std::ios::binary);
		if (!nf_file)
		{
			std::cerr << "ERROR: Failed to open input file: " << next_filename << std::endl;
			continue;
		}

		// Read the file header into an initial buffer.
		const unsigned int initialBufSize = sizeof(fileHeaderV2_t);
		std::vector<uint8_t> header_buf(initialBufSize);
		nf_file.read((char*)&header_buf[0], initialBufSize);
		bytes_read_from_disk += initialBufSize;

		// Parse the file and check if the input file is valid.
		const fileHeaderV2_t* fileHeader = reinterpret_cast<fileHeaderV2_t*>(&header_buf[0]);
		if (fileHeader->magic != MAGIC || fileHeader->version != LAYOUT_VERSION_2)
		{
			std::cerr << "ERROR: Invalid magic value for nffile: " << next_filename << std::endl;
			continue;
		}

		// Check whether the input file contains compressed flows.
		const block_compression compression_type = (block_compression)fileHeader->compression;

		// Loop the blocks inside the input file.
		uint32_t skipped_records = 0;
		for (unsigned int i = 0; i < fileHeader->NumBlocks; ++i)
		{
			// Read the next block into a local buffer.
			dataBlock_t blockHeader;
			nf_file.read((char*)&blockHeader, sizeof(blockHeader));
			bytes_read_from_disk += sizeof(blockHeader);

			// Read the entire block into a buffer.
			const unsigned int blockSize = blockHeader.size;
			uint8_t* block_buffer = new uint8_t[blockSize];
			nf_file.read((char*)block_buffer, blockSize);
			bytes_read_from_disk += blockSize;

			// Only parse block type 3 blocks.
			if (blockHeader.type == DATA_BLOCK_TYPE_3)
			{
				// If the records in the opened file are compressed, we first need to decompress them.
				if ((blockHeader.flags & 1) == 0)
				{
					if (compression_type == block_compression::lzo_compressed)
					{
						uint8_t* lzo_buffer = new uint8_t[blockSize * 8];
						lzo_uint new_len;
						if (lzo1x_decompress(block_buffer, blockSize, lzo_buffer, &new_len, NULL) != LZO_E_OK)
						{
							std::cerr << "ERROR: LZO decompression failed on block #" << i << "!" << std::endl;
							delete[] block_buffer;
							delete[] lzo_buffer;
							break;
						}

						// Decompression succeeded, continue working with the decompressed one.
						delete[] block_buffer;
						block_buffer = lzo_buffer;
						blockHeader.size = new_len;
					}
					else if (compression_type == block_compression::lz4_compressed)
					{
						uint8_t* lz4_buffer = NULL;
						const uint32_t decompressed_size = decompress_block_lz4(block_buffer, blockSize, &lz4_buffer);
						if (decompressed_size == 0xFFFFFFFF)
						{
							std::cerr << "ERROR: LZ4 decompression failed on block #" << i << "!" << std::endl;
							delete[] lz4_buffer;
							delete[] block_buffer;
							break;
						}

						// Success!
						delete[] block_buffer;
						block_buffer = lz4_buffer;
						blockHeader.size = decompressed_size;
					}
				}

				// Get a pointer to the first record in the block.
				record_header_t* record = reinterpret_cast<record_header_t*>(block_buffer);

				// Loop through the records in the current block.
				uint32_t size_iter = 0;
				for (unsigned int r = 0; r < blockHeader.NumRecords && size_iter < blockHeader.size; ++r)
				{
					// Parse V3 records.
					if (record->type == V3Record)
					{
						// Get v3 header and get to the elements.
						const recordHeaderV3_t* v3_header = (recordHeaderV3_t*)record;
						const uint32_t num_elements = v3_header->numElements;
						const uint8_t* element_ptr = (uint8_t*)record + sizeof(recordHeaderV3_t);
						const uint8_t* record_end = (uint8_t*)record + record->size;

						// Iterate over the elements and parse them.
						uint32_t ipv4_src = 0;
						uint32_t ipv4_dst = 0;
						uint64_t in_packets = 0;
						uint64_t in_bytes = 0;
						for (uint32_t e = 0; e < num_elements && element_ptr < record_end; ++e)
						{
							const elementHeader_t* element = (elementHeader_t*)element_ptr;
//							std::cout << "element type = " << element->type << ", length = " << element->length << std::endl;
							if (element->type == EXcntFlowID)
							{
								// Extract counters from flow record.
								const EXcntFlow_t* counters = (EXcntFlow_t*)(element_ptr + sizeof(elementHeader_t));
//								std::cout << "INFO: flows = " << counters->flows << ", packets = " << counters->outPackets << ", bytes = " << counters->outBytes << std::endl;
							}
							else if (element->type == EXipv4FlowID)
							{
								// Parse IPv4 extension.
								const EXipv4Flow_t* ipv4_ext = (EXipv4Flow_t*)(element_ptr + sizeof(elementHeader_t));
								ipv4_src = ipv4_ext->srcAddr;
								ipv4_dst = ipv4_ext->dstAddr;
							}
							else if (element->type == EXgenericFlowID)
							{
								// Generic flow data including counters.
								const EXgenericFlow_t* generic_flow = (EXgenericFlow_t*)(element_ptr + sizeof(elementHeader_t));
								in_packets = generic_flow->inPackets;
								in_bytes = generic_flow->inBytes;
							}
							else
							{
								// Not yet implemented --> we only need to test the counters for now.
							}

							// Increment pointer to refer to the next element.
							element_ptr += element->length;
						}

						// Check if there is anything we would like to print.
						if (ipv4_src && ipv4_dst)
						{
							// Increment relevant counters.
							num_flows_seen++;
							uniq_dst_by_src_v4[ipv4_src].insert(ipv4_dst);
						}
					}
					else
					{
						std::cerr << "INFO: Skipped record with type = " << record->type << ", size = " << record->size << std::endl;
					}

					// Add the size of the record to the pointer to follow up to the next record.
					record = reinterpret_cast<record_header_t*>((char*)record + record->size);
					size_iter += record->size;
				}
			}

			// Free buffer used to store block, compressed or not.
			delete[] block_buffer;
		}

		// Increment relevant counters.
		num_files_processed++;
	}

	// Start constructing the output. If JSON output is requested, we will include the metadata of the analysis.
	if (output_format == "json")
	{
		std::cout << "{\"metadata\":{\"num_files_processed\":" << num_files_processed << ",\"num_flows_seen\":" << num_flows_seen <<
			",\"gbytes_read\":" << (double)bytes_read_from_disk / 1024 / 1024 / 1024 << "},";
	}

	// Which statistics were requested?
	if (count_mode == "dstcount/src")
	{
		// Compute Pareto analysis on the number of destinations per source.
		std::vector<std::pair<uint32_t, uint32_t>> analyzed_dst_by_src;
		pareto_analysis(uniq_dst_by_src_v4, analyzed_dst_by_src);

		// Create output structure for JSON.
		if (output_format == "json")
		{
			std::cout << "\"dst_count_by_src\":[";
		}
		else if (output_format == "csv")
		{
			std::cout << "src_ip,uniq_dsts" << std::endl;
		}

		// Dump number of unique destination IP addresses by source IP address.
		for (auto kv_it = analyzed_dst_by_src.begin();;)
		{
			// Output next line in either output format.
			if (output_format == "json")
			{
				std::cout << "{\"src_ip\":\"" << ipv4_to_str(kv_it->first) << "\",\"uniq_dsts\":" << kv_it->second << "}";
			}
			else if (output_format == "csv")
			{
				std::cout << ipv4_to_str(kv_it->first) << "," << kv_it->second;
			}

			// Fix line / element endings.
			if (++kv_it != analyzed_dst_by_src.end())
			{
				if (output_format == "json")
				{
					std::cout << ",";
				}
				else if (output_format == "csv")
				{
					std::cout << std::endl;
				}
			}
			else
			{
				break;
			}
		}

		// Finalize output in JSON.
		if (output_format == "json")
		{
			std::cout << "]}";
		}
	}

	std::cout << std::endl;

	return 0;
}
