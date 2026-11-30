#pragma once
#include "mycommon.h"
#include "metro/MetroTypes.h"

class MetroModel;

namespace mex {

class AssetInspector {
public:
    static CharString InspectVfxSummaryJson();
    static CharString InspectModelJson(MetroModel* loadedModel, MyHandle fileHandle);
    static CharString InspectMotionCurvesJson(MetroModel* loadedModel,
                                              MyHandle modelHandle,
                                              size_t motionIdx,
                                              const CharString& boneFilter = "",
                                              size_t maxSamplesPerCurve = 8);
    static CharString InspectTextureJson(MyHandle fileHandle);
    static CharString InspectConfigBinJson(const CharString& filter = "",
                                           size_t offset = 0,
                                           size_t limit = 200);
    static CharString InspectLocalizationJson(MyHandle fileHandle,
                                              const CharString& filter = "",
                                              size_t offset = 0,
                                              size_t limit = 100);
    static CharString InspectSoundJson(MyHandle fileHandle);
};

} // namespace mex
