#ifndef GAME_CONFIG_H
#define GAME_CONFIG_H

#include "config.h"
#include "circuit_desc.h"

struct GameConfig : Configuration
{
    std::filesystem::path filename;
    
    GameConfig(const CircuitDesc* desc, const char* name);

    bool load()
    {
        Configuration::load(filename);
        return save();  // Create file if it doesn't exist
    }

    bool save()
    {
        return Configuration::save(filename);
    }

    bool operator==(const GameConfig& g) const { return filename == g.filename; }

    static bool isDipswitch(const ChipDesc* chip);
    static bool isPotentiometer(const ChipDesc* chip);

private:
    bool addSettings(const CircuitDesc* desc);
};

#endif
