//
//  data_configuration.cpp
//  blocksci
//
//  Created by Harry Kalodner on 8/1/17.
//
//

#include "data_configuration.hpp"

#include <nlohmann/json.hpp>

#include <fstream>
#include <stdexcept>

using json = nlohmann::json;

namespace blocksci {
    namespace {
        constexpr auto incompatibleVersion = "Incompatible BlockSci data version. Generate a new config and reparse into a fresh data directory.";

        filesystem::path versionFile(const filesystem::path &directory) {
            return directory / "index.version";
        }

        void checkDataDirectory(const filesystem::path &directory) {
            std::ifstream input(versionFile(directory).str());
            std::string version, extra;
            if (!(input >> version) || version != std::to_string(dataVersion) || input >> extra) {
                throw std::runtime_error(incompatibleVersion);
            }
        }
    }

    void prepareDataDirectory(const filesystem::path &directory) {
        auto marker = versionFile(directory);
        if (marker.exists()) {
            checkDataDirectory(directory);
            return;
        }
        // A new config may point at an existing index with a different config name.
        for (auto name : {"chain", "scripts", "parser", "hashIndex", "addressesDb", "mempool"}) {
            if ((directory / name).exists()) {
                throw std::runtime_error(incompatibleVersion);
            }
        }
        std::ofstream output(marker.str());
        output << dataVersion << '\n';
        output.close();
        if (!output) {
            throw std::runtime_error("Cannot write BlockSci index version to " + marker.str());
        }
    }
    
    DataConfiguration loadBlockchainConfig(const std::string &configPath, bool errorOnReorg, BlockHeight blocksIgnored) {
        auto jsonConf = loadConfig(configPath);
        checkVersion(jsonConf);
        
        ChainConfiguration chainConfig = jsonConf.at("chainConfig");
        return {configPath, chainConfig, errorOnReorg, blocksIgnored};
    }
    
    void createDirectory(const filesystem::path &dir) {
        if(!dir.exists()){
            filesystem::create_directory(dir);
        }
    }
    
    json loadConfig(const std::string &configFilePath) {
        filesystem::path configFile{configFilePath};
        
        if(!configFile.exists() || !configFile.is_file()) {
            std::stringstream ss;
            ss << "Error, path " << configFile.str() << " must point to to existing blocksci config file";
            throw std::runtime_error(ss.str());
        }
        
        std::ifstream rawConf(configFile.str());
        json jsonConf;
        rawConf >> jsonConf;
        return jsonConf;
    }

    /** Checks whether the provided config file's version matches the config file version of the running program */
    void checkVersion(const json &jsonConf) {
        uint64_t versionNum = jsonConf.at("version");
        if (versionNum != dataVersion) {
            throw std::runtime_error(incompatibleVersion);
        }
    }
    
    DataConfiguration::DataConfiguration(const std::string &configPath_, ChainConfiguration &chainConfig_, bool errorOnReorg_, BlockHeight blocksIgnored_) : configPath(configPath_), errorOnReorg(errorOnReorg_), blocksIgnored(blocksIgnored_), chainConfig(chainConfig_) {
        checkDataDirectory(chainConfig.dataDirectory);
        createDirectory(scriptsDirectory());
        createDirectory(chainDirectory());
        createDirectory(mempoolDirectory());
    }
}
