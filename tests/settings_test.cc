// Every bots.* key the module reads must be a key in settings/bots.lua.example.
// Not part of the xi_map build (.cc). From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror tests/settings_test.cc -o /tmp/settings_test && /tmp/settings_test

#include <cctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <string_view>

namespace fs = std::filesystem;

auto readFile(const fs::path& path) -> std::string
{
    std::ifstream in(path);
    if (!in)
    {
        return {};
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// Drop // and /* */ comments, leaving string literals alone.
auto stripComments(const std::string& text) -> std::string
{
    std::string out;
    out.reserve(text.size());
    bool inStr = false;
    char quote = 0;
    bool line = false;
    bool block = false;
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        const char c = text[i];
        if (line)
        {
            if (c == '\n')
            {
                line = false;
                out.push_back(c);
            }
            continue;
        }
        if (block)
        {
            if (c == '*' && i + 1 < text.size() && text[i + 1] == '/')
            {
                block = false;
                ++i;
            }
            else if (c == '\n')
            {
                out.push_back(c);
            }
            continue;
        }
        if (inStr)
        {
            out.push_back(c);
            if (c == '\\' && i + 1 < text.size())
            {
                out.push_back(text[++i]);
                continue;
            }
            if (c == quote)
            {
                inStr = false;
            }
            continue;
        }
        if (c == '"' || c == '\'')
        {
            inStr = true;
            quote = c;
            out.push_back(c);
            continue;
        }
        if (c == '/' && i + 1 < text.size() && text[i + 1] == '/')
        {
            line = true;
            ++i;
            continue;
        }
        if (c == '/' && i + 1 < text.size() && text[i + 1] == '*')
        {
            block = true;
            ++i;
            continue;
        }
        out.push_back(c);
    }
    return out;
}

auto isKeyStart(const char c) -> bool
{
    return c >= 'A' && c <= 'Z';
}

auto isKeyChar(const char c) -> bool
{
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

// Top-level assignments inside xi.settings.bots. Nested tables (ACTIVITY_WEIGHTS) are not keys.
auto exampleKeys(const std::string& text) -> std::set<std::string>
{
    std::set<std::string> keys;
    int depth = 0;
    std::size_t i = 0;
    while (i < text.size())
    {
        const std::size_t start = i;
        while (i < text.size() && text[i] != '\n')
        {
            ++i;
        }
        const std::string line = text.substr(start, i - start);
        if (i < text.size())
        {
            ++i;
        }

        std::size_t col = 0;
        while (col < line.size() && std::isspace(static_cast<unsigned char>(line[col])) != 0)
        {
            ++col;
        }
        if (depth == 1 && col < line.size() && isKeyStart(line[col]))
        {
            const std::size_t name = col;
            while (col < line.size() && isKeyChar(line[col]))
            {
                ++col;
            }
            std::size_t eq = col;
            while (eq < line.size() && std::isspace(static_cast<unsigned char>(line[eq])) != 0)
            {
                ++eq;
            }
            if (eq < line.size() && line[eq] == '=')
            {
                keys.emplace(line.substr(name, col - name));
            }
        }
        for (const char c : line)
        {
            if (c == '{')
            {
                ++depth;
            }
            else if (c == '}')
            {
                --depth;
            }
        }
    }
    return keys;
}

auto readKeys(const std::string& text) -> std::set<std::string>
{
    std::set<std::string> keys;
    const std::string code = stripComments(text);
    for (std::size_t i = 0; i + 6 < code.size(); ++i)
    {
        // "bots.KEY"
        if (code[i] == '"' && code.compare(i, 6, "\"bots.") == 0)
        {
            std::size_t col = i + 6;
            if (col < code.size() && isKeyStart(code[col]))
            {
                const std::size_t name = col;
                while (col < code.size() && isKeyChar(code[col]))
                {
                    ++col;
                }
                if (col < code.size() && code[col] == '"')
                {
                    keys.emplace(code.substr(name, col - name));
                }
            }
        }
        // xi.settings.bots table field, ["KEY"]
        if (code[i] == '[' && i + 1 < code.size() && code[i + 1] == '"')
        {
            std::size_t col = i + 2;
            if (col < code.size() && isKeyStart(code[col]))
            {
                const std::size_t name = col;
                while (col < code.size() && isKeyChar(code[col]))
                {
                    ++col;
                }
                if (col + 1 < code.size() && code[col] == '"' && code[col + 1] == ']')
                {
                    keys.emplace(code.substr(name, col - name));
                }
            }
        }
    }
    return keys;
}

auto main() -> int
{
    const fs::path root = fs::current_path();
    const auto exampleText = readFile(root / "settings" / "bots.lua.example");
    if (exampleText.empty())
    {
        std::cerr << "settings/bots.lua.example not found; run from the repo root\n";
        return 1;
    }
    const auto example = exampleKeys(exampleText);
    if (example.size() < 50)
    {
        std::cerr << "parsed only " << example.size() << " example keys\n";
        return 1;
    }

    // Switches the module must keep in the example by name, read or not.
    for (const char* key : { "RECRUIT_NEAR", "PARTY_LOCAL_FIRST", "ZONE_PRESENCE", "ZONE_PRESENCE_FLOORS", "MEET_FIX", "MOVE_HOP_MINUTES", "MOVE_FALLBACK_SECONDS" })
    {
        if (!example.contains(key))
        {
            std::cerr << "settings/bots.lua.example lacks " << key << "\n";
            return 1;
        }
    }

    std::set<std::string> read;
    int files = 0;
    for (const auto& entry : fs::recursive_directory_iterator(root))
    {
        if (!entry.is_regular_file())
        {
            continue;
        }
        const auto path = entry.path();
        const auto rel = path.lexically_relative(root).generic_string();
        if (rel.rfind(".git", 0) == 0 || rel.rfind("tests/", 0) == 0 || rel.rfind("tools/", 0) == 0)
        {
            continue;
        }
        const auto ext = path.extension().string();
        if (ext != ".cpp" && ext != ".h" && ext != ".hpp")
        {
            continue;
        }
        const auto keys = readKeys(readFile(path));
        read.insert(keys.begin(), keys.end());
        ++files;
    }
    if (files < 10 || read.size() < 50)
    {
        std::cerr << "parsed " << read.size() << " read keys from " << files << " files\n";
        return 1;
    }

    int missing = 0;
    for (const auto& key : read)
    {
        if (!example.contains(key))
        {
            std::cerr << "missing from settings/bots.lua.example: " << key << "\n";
            ++missing;
        }
    }
    if (missing != 0)
    {
        std::cerr << missing << " read key" << (missing == 1 ? "" : "s") << " missing\n";
        return 1;
    }
    std::cout << "ok " << read.size() << " keys, " << example.size() << " in the example\n";
    return 0;
}
