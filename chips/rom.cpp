#include <algorithm>
#include <filesystem>
#include <format>
#include <nall/platform.hpp>
#include <nall/unzip.hpp>
#include <phoenix.hpp>

#include "rom.h"
#include "../circuit_desc.h"

using namespace nall;

// in main.cpp
extern const std::filesystem::path& application_path();

static const RomDesc* cached_rom = nullptr;
static nall::vector<uint8_t> rom_data; // empty if it wasn't found

static bool open_zip(unzip& zip, const std::string& name)
{
    for(const char* folder : { "roms", "../../roms" })
        if(zip.open((application_path() / folder / (name + ".zip")).string().c_str())) return true;
    return false;
}

// The correct CRC is more important than the name
static unzip::File* find_rom(unzip& zip, const RomDesc& rom)
{
    for(unzip::File& f : zip.file)
        if(f.crc32 == rom.crc || f.crc32 == rom.alt_crc) return &f;
    for(unzip::File& f : zip.file)
        if(f.name == rom.rom_name.c_str()) return &f;
    return nullptr;
}

uint8_t RomDesc::get_data(const RomDesc* rom, unsigned offset)
{
    if(cached_rom != rom)
    {
        cached_rom = rom;
        rom_data.reset();

        unzip zip;
        if(open_zip(zip, rom->file_name))
            if(unzip::File* f = find_rom(zip, *rom))
                rom_data = zip.extract(*f);
    }

    return offset < rom_data.size() ? rom_data[offset] : 0xff;
}

void RomDesc::clear_cache()
{
    cached_rom = nullptr;
}

std::vector<std::string> RomDesc::check(const CircuitDesc* desc)
{
    std::vector<std::string> problems;
    auto add = [&](std::string problem)
    {
        if(std::find(problems.begin(), problems.end(), problem) == problems.end()) // some chips have the same ROM
            problems.push_back(std::move(problem));
    };

    std::string open_name;
    unzip zip;
    bool opened = false;

    auto check_chips = [&](const CircuitDesc* d)
    {
        for(const ChipInstance& instance : d->get_chips())
        {
            const RomDesc* rom = instance.rom;
            if(!rom) continue;

            if(open_name != rom->file_name)
            {
                open_name = rom->file_name;
                opened = open_zip(zip, open_name);
            }

            if(!opened)
                add(std::format("{}.zip not found", rom->file_name));
            else if(const unzip::File* f = find_rom(zip, *rom); !f)
                add(std::format("{}.zip: {} with CRC {:08x} not found", rom->file_name, rom->rom_name, rom->crc));
            else if(f->crc32 != rom->crc && f->crc32 != rom->alt_crc)
                add(std::format("{}.zip: {} has CRC {:08x} instead of {:08x}", rom->file_name, rom->rom_name, f->crc32, rom->crc));
        }
    };

    check_chips(desc);
    for(const SubcircuitDesc& d : desc->get_sub_circuits())
        check_chips(d.desc());

    return problems;
}
