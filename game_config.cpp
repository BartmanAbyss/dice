#include <nall/platform.hpp>
#include <nall/directory.hpp>

#include "game_config.h"
#include "chips/dipswitch.h"

using namespace nall;

bool GameConfig::isDipswitch(const ChipDesc* chip)
{
    return chip == chip_DIPSWITCH ||
           chip == chip_DIPSWITCH_SP4T ||
           chip == chip_53137 || 
           chip == chip_DIPSWITCH_4SPST;
}

bool GameConfig::isPotentiometer(const ChipDesc* chip)
{
    return chip == chip_POT_555_ASTABLE ||
           chip == chip_POT_555_MONO;
}

GameConfig::GameConfig(const CircuitDesc* desc, const char* name)
{
    // Load config file
	auto config_path = configpath() / "dice";
	std::filesystem::create_directories(config_path);
	filename = (config_path / (std::string(name) + "settings.cfg")).string();

    bool has_config = addSettings(desc);
    for(const SubcircuitDesc& d : desc->get_sub_circuits())
        has_config |= addSettings(d.desc());

    if(has_config && Settings::use_files) load();
}

// Find all DIP switches and potentiometers in a circuit desc, append to game configuration
bool GameConfig::addSettings(const CircuitDesc* desc)
{
    bool found = false;

    for(const ChipInstance& instance : desc->get_chips())
    {
        if(isDipswitch(instance.chip))
        {
            DipswitchBase* d = (DipswitchBase*)instance.custom_data;
            append(d->state, d->name);
            found = true;
        }
        else if(isPotentiometer(instance.chip))
        {
            PotentiometerBase* d = (PotentiometerBase*)instance.custom_data;
            append(d->current_val, d->name);
            found = true;
        }
    }

    return found;
}
