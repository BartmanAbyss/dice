#ifndef UNZIP_H
#define UNZIP_H

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

// Reads zip files. Only what is needed for ROMs: no encryption, no zip64, no compression other than deflate.
class ZipFile
{
public:
    struct File
    {
        std::string name;
        uint32_t crc32;
        uint32_t size;

    private:
        friend class ZipFile;
        uint32_t compressed_size;
        uint16_t method;
        size_t offset; // of the compressed data
    };
    std::vector<File> files;

    // false if it doesn't exist or is damaged
    bool open(const std::filesystem::path& filename);

    // Empty if it is damaged
    std::vector<uint8_t> extract(const File& file) const;

private:
    std::vector<uint8_t> data;

    uint32_t read(size_t offset, int bytes) const; // little endian
    bool read_directory();
};

#endif
