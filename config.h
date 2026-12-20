#ifndef CONFIG_H
#define CONFIG_H

#include <filesystem>
#include <string>
#include <variant>
#include <vector>

// A list of variables that are saved in a text file, one "name = value" per line
class Configuration
{
public:
    typedef std::variant<bool*, int*, unsigned*, double*, std::string*> Value;

    // The variable must exist as long as the configuration
    template<typename T> void append(T& data, const std::string& name) { items.push_back({ name, &data }); }

    // Variables that are not in the file, or not readable, keep their value
    bool load(const std::filesystem::path& filename);
    bool save(const std::filesystem::path& filename) const;

private:
    struct Item
    {
        std::string name;
        Value value;
    };
    std::vector<Item> items;
};

// Where the configuration files are, created if necessary
std::filesystem::path config_directory();

// For ImGui, SDL and the log. path::string() can't represent all names on Windows.
std::string to_utf8(const std::filesystem::path& path);

#endif
