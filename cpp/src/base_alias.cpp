#include "base_alias.hpp"

#include <algorithm>
#include <fstream>

namespace LoggingTracker
{
    namespace
    {
        std::string Trim(std::string s)
        {
            while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t'))
            {
                s.pop_back();
            }
            size_t start = 0;
            while (start < s.size() && (s[start] == ' ' || s[start] == '\t'))
            {
                ++start;
            }
            return s.substr(start);
        }
    } // namespace

    BaseAliasStore::BaseAliasStore(std::filesystem::path ini_path)
        : m_ini_path(std::move(ini_path))
    {
        Load();
    }

    void BaseAliasStore::Load()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_aliases.clear();
        std::error_code ec;
        if (!std::filesystem::exists(m_ini_path, ec))
        {
            return;
        }
        std::ifstream in(m_ini_path);
        if (!in.is_open())
        {
            return;
        }
        std::string line;
        while (std::getline(in, line))
        {
            line = Trim(line);
            if (line.empty() || line[0] == '#' || line[0] == ';')
            {
                continue;
            }
            const size_t eq = line.find('=');
            if (eq == std::string::npos || eq == 0)
            {
                continue;
            }
            const std::string key = Trim(line.substr(0, eq));
            const std::string val = Trim(line.substr(eq + 1));
            if (!key.empty() && !val.empty())
            {
                m_aliases[key] = val;
            }
        }
    }

    bool BaseAliasStore::Save() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return SaveUnlocked();
    }

    bool BaseAliasStore::SaveUnlocked() const
    {
        std::error_code ec;
        if (m_ini_path.has_parent_path())
        {
            std::filesystem::create_directories(m_ini_path.parent_path(), ec);
        }
        std::ofstream out(m_ini_path, std::ios::trunc);
        if (!out.is_open())
        {
            return false;
        }
        out << "# Base camp aliases (base_camp_id=Display Name)\n";
        for (const auto& [id, name] : m_aliases)
        {
            out << id << "=" << name << "\n";
        }
        return true;
    }

    std::string BaseAliasStore::GetDisplayName(const std::string& base_id)
    {
        if (base_id.empty())
        {
            return "All Bases";
        }
        std::lock_guard<std::mutex> lock(m_mutex);
        const auto it = m_aliases.find(base_id);
        if (it != m_aliases.end() && !it->second.empty())
        {
            return it->second;
        }
        auto ord = std::find(m_auto_order.begin(), m_auto_order.end(), base_id);
        if (ord == m_auto_order.end())
        {
            m_auto_order.push_back(base_id);
            ord = m_auto_order.end() - 1;
        }
        const size_t idx = static_cast<size_t>(ord - m_auto_order.begin()) + 1;
        return "Base " + std::to_string(idx);
    }

    void BaseAliasStore::SetAlias(const std::string& base_id, const std::string& alias)
    {
        if (base_id.empty())
        {
            return;
        }
        std::lock_guard<std::mutex> lock(m_mutex);
        const std::string cleaned = Trim(alias);
        if (cleaned.empty())
        {
            m_aliases.erase(base_id);
        }
        else
        {
            m_aliases[base_id] = cleaned;
        }
        SaveUnlocked();
    }
} // namespace LoggingTracker
