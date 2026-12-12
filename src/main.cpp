#include <pl/Mod.hpp>

#include "Common.hpp"
#include "Engine.hpp"

namespace {

class ColdLyricsMod final {
public:
    static ColdLyricsMod& instance() {
        static ColdLyricsMod value;
        return value;
    }

    bool load(pl::mod::ModContext& context) {
        cl::logInfo("ColdLyrics %s loading (mod dir: %s)", context.info().version.c_str(),
                    context.modRootPath().string().c_str());
        cl::Engine::get().init(context.javaVm(), context.configDir(), context.dataDir(), context.resourceDir(),
                               context.info().version);
        return true;
    }

    bool enable() { return cl::Engine::get().start(); }

    bool disable() {
        cl::Engine::get().stop();
        return true;
    }

    bool unload() {
        cl::logInfo("ColdLyrics unloaded");
        return true;
    }
};

}  // namespace

PL_REGISTER_MOD(ColdLyricsMod, ColdLyricsMod::instance());
