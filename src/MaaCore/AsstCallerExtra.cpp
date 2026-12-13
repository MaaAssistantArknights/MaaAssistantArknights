#include "AsstCallerExtra.h"

#if ASST_WITH_EXTRA_CALLERS

#include "Assistant.h"
#include "Config/Miscellaneous/ItemConfig.h"
#include "Config/Miscellaneous/TilePack.h"
#include "Controller/Controller.h"
#include "Controller/PlayToolsController.h"

static constexpr AsstBool AsstTrue = 1;
static constexpr AsstBool AsstFalse = 0;

extern "C"
{
    struct AsstMapLevelKey ASSTAPI AsstGetMapLevelKey(const char* key)
    {
        if (!key) {
            return { nullptr, nullptr, nullptr, nullptr };
        }
        const auto& level_metadata = asst::Tile.find(key);
        if (!level_metadata) {
            return { nullptr, nullptr, nullptr, nullptr };
        }
        thread_local Map::LevelKey level_key;
        level_key = level_metadata->first;
        return { level_key.stageId.c_str(), level_key.code.c_str(), level_key.levelId.c_str(), level_key.name.c_str() };
    }

    const char* ASSTAPI AsstGetItemName(const char* id)
    {
        static const std::string empty;
        thread_local std::string item_id, item_name;
        if (!id) {
            item_id = empty;
        }
        else {
            item_id = id;
        }
        item_name = asst::ItemData.get_item_name(item_id);
        return item_name.c_str();
    }

    AsstBool ASSTAPI AsstReleaseScreencap(AsstHandle handle)
    {
        auto* assistant = dynamic_cast<asst::Assistant*>(handle);
        if (!assistant) {
            return AsstFalse;
        }
        const auto ctrler = assistant->ctrler();
        if (!ctrler) {
            return AsstFalse;
        }
        auto* playtools = dynamic_cast<asst::PlayToolsController*>(ctrler->get_underlying());
        if (!playtools) {
            return AsstFalse;
        }
        return playtools->release_screencap() ? AsstTrue : AsstFalse;
    }
}

#endif // ASST_WITH_EXTRA_CALLERS
