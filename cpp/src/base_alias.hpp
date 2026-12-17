#pragma once

#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace LoggingTracker
{
    class BaseAliasStore
    {
      public:
        explicit BaseAliasStore(std::filesystem::path ini_path);

        void Load();
        bool Save() const;

        std::string GetDisplayName(const std::string& base_id);
        void SetAlias(const std::string& base_id, const std::string& alias);

      private:
        bool SaveUnlocked() const;

        mutable std::mutex m_mutex;
        std::filesystem::path m_ini_path;
        std::map<std::string, std::string> m_aliases;
        std::vector<std::string> m_auto_order;
    };
} // namespace LoggingTracker
