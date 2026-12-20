#include "config.h"

#include <charconv>
#include <cstdlib>
#include <format>
#include <fstream>
#include <string_view>
#include <type_traits>

#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#endif

static std::string_view trim(std::string_view s)
{
    const size_t first = s.find_first_not_of(" \t\r");
    if(first == s.npos) return {};
    return s.substr(first, s.find_last_not_of(" \t\r") - first + 1);
}

static std::string_view remove_comment(std::string_view line)
{
    bool quoted = false;
    for(size_t i = 0; i < line.size(); i++)
    {
        if(line[i] == '"') quoted = !quoted;
        if(line[i] == '#' && !quoted) return line.substr(0, i);
    }
    return line;
}

static void parse(std::string_view s, const Configuration::Value& value)
{
    std::visit([&](auto* data)
    {
        typedef std::remove_pointer_t<decltype(data)> T;

        if constexpr(std::is_same_v<T, bool>)
        {
            if(s == "true" || s == "false") *data = s == "true";
        }
        else if constexpr(std::is_same_v<T, std::string>)
        {
            if(s.starts_with('"')) s.remove_prefix(1);
            if(s.ends_with('"')) s.remove_suffix(1);
            *data = s;
        }
        else if constexpr(std::is_same_v<T, double>)
        {
            // Not from_chars, Apple's library only has it for integers
            const std::string text(s);
            char* end;
            const double d = strtod(text.c_str(), &end);
            if(end != text.c_str()) *data = d;
        }
        else
            std::from_chars(s.data(), s.data() + s.size(), *data); // doesn't change it if there is no number
    }, value);
}

static std::string to_text(const Configuration::Value& value)
{
    return std::visit([](const auto* data) -> std::string
    {
        typedef std::remove_cvref_t<decltype(*data)> T;

        if constexpr(std::is_same_v<T, std::string>)
            return '"' + *data + '"';
        else if constexpr(std::is_same_v<T, double>)
        {
            std::string s = std::format("{:f}", *data);
            while(s.ends_with('0') && !s.ends_with(".0")) s.pop_back();
            return s;
        }
        else
            return std::format("{}", *data);
    }, value);
}

bool Configuration::load(const std::filesystem::path& filename)
{
    std::ifstream file(filename, std::ios::binary);
    if(!file) return false;

    for(std::string text; std::getline(file, text);)
    {
        const std::string_view line = remove_comment(text);
        const size_t separator = line.find(" = ");
        if(separator == line.npos) continue;

        const std::string_view name = trim(line.substr(0, separator));
        for(const Item& item : items)
            if(item.name == name)
            {
                parse(trim(line.substr(separator + 3)), item.value);
                break;
            }
    }
    return true;
}

bool Configuration::save(const std::filesystem::path& filename) const
{
    std::ofstream file(filename, std::ios::binary);
    for(const Item& item : items)
        file << item.name << " = " << to_text(item.value) << "\r\n";
    file.close();
    return bool(file);
}

std::filesystem::path config_directory()
{
    std::filesystem::path path;
#ifdef _WIN32
    wchar_t buffer[MAX_PATH] = L"";
    SHGetFolderPathW(nullptr, CSIDL_APPDATA | CSIDL_FLAG_CREATE, nullptr, 0, buffer);
    path = buffer;
#else
    if(const char* home = getenv("HOME")) path = home;
#ifdef __APPLE__
    path /= "Library/Application Support";
#else
    path /= ".config";
#endif
#endif
    path /= "dice";

    std::error_code error;
    std::filesystem::create_directories(path, error);
    return path;
}

std::string to_utf8(const std::filesystem::path& path)
{
    const std::u8string s = path.u8string();
    return std::string(s.begin(), s.end());
}
