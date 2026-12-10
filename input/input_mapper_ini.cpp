// input_mapper_ini.cpp -- InputMapper <-> iniFile. See input_mapper_ini.h.
#include "input_mapper_ini.h"

#include "iniFile.h"

namespace
{
// A value can legitimately be empty ("unbound"), so absence needs a marker
// that no real value can contain (the ini library rejects newlines in values).
const char kMissing[] = "\n<missing>\n";

bool Lookup(const std::string& section, const std::string& key, std::string& value)
{
    std::string v = get_config_string(section, key, std::string(kMissing));
    if (v == kMissing) return false;
    value = v;
    return true;
}
}

bool InputMapperLoadIni(InputMapper& mapper, const char* section)
{
    const std::string sec = (section && section[0]) ? section : "input";
    if (!has_config_section(sec)) return false;

    std::string dummy;
    const bool hasVersion = Lookup(sec, "version", dummy);
    const bool hasLegacy = Lookup(sec, "action_count", dummy);
    if (!hasVersion && hasLegacy)
    {
        mapper.ImportLegacy(Lookup, sec);
        return true;
    }
    mapper.Deserialize([&sec](const std::string& key, std::string& value) {
        return Lookup(sec, key, value);
    });
    return true;
}

bool InputMapperSaveIni(const InputMapper& mapper, const char* section)
{
    const std::string sec = (section && section[0]) ? section : "input";
    std::vector<std::pair<std::string, std::string>> kv;
    mapper.Serialize(kv);
    bool ok = true;
    ini_begin_batch();                       // what IniBatch does, but we want the result
    for (const auto& p : kv)
        if (!set_config_string(sec, p.first, p.second)) ok = false;
    if (!ini_end_batch()) ok = false;
    return ok;
}
