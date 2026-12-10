#pragma once

#include "common.h"
#include "db.h"
#include "vision.h"

namespace dh {

json AnalyzeDraft(const GameDatabase& db, const std::string& heroId, const std::vector<std::string>& allies,
                  Lang lang = Lang::En);
json AdviseNextSkill(const GameDatabase& db, const std::string& heroId, const std::vector<int>& skillLevels,
                     const std::string& buildFocus, bool skillPointReady, Lang lang = Lang::En,
                     const std::vector<std::string>& ownedSouvs = {});
json BuildUpgradeChain(const GameDatabase& db, const std::string& startId,
                       const std::vector<std::string>& preferredTargets, int maxDepth = 4, Lang lang = Lang::En);
json BuildLocalAdvice(const LocalDetection& det, const GameDatabase& db, const json& runState,
                      const std::string& scanId, const std::string& captureSource = "dota2_live",
                      int capW = 1280, int capH = 788, bool hasSavedImage = false, Lang lang = Lang::En);

}  // namespace dh
