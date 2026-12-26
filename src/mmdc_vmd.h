#ifndef MMDC_VMD_H
#define MMDC_VMD_H
#include "mmdc_math.h"

typedef struct VmdCurve { float x1, y1, x2, y2; } VmdCurve;
typedef struct VmdBoneKey { uint32_t frame; Vec3 translation; Quat rotation; VmdCurve cx, cy, cz, cr; } VmdBoneKey;
typedef struct VmdMorphKey { uint32_t frame; float weight; } VmdMorphKey;
typedef struct VmdIkState { uint32_t frame; char *boneName; int enabled; } VmdIkState;
typedef struct VmdBoneTrack { char *name; VmdBoneKey *keys; int count, cap; } VmdBoneTrack;
typedef struct VmdMorphTrack { char *name; VmdMorphKey *keys; int count, cap; } VmdMorphTrack;
typedef struct VmdMotion {
    char *header, *modelName;
    VmdBoneTrack *boneTracks; int boneTrackCount, boneTrackCap;
    VmdMorphTrack *morphTracks; int morphTrackCount, morphTrackCap;
    VmdIkState *ikStates; int ikCount, ikCap;
    int cameraKeyCount, lightKeyCount, selfShadowKeyCount, propertyKeyCount;
    uint32_t maxFrame;
    int boneKeyCount, morphKeyCount;
} VmdMotion;

int vmd_load(VmdMotion *m, const wchar_t *path, char *err, size_t errCap);
void vmd_free(VmdMotion *m);
float vmd_ease(const VmdCurve *c, float t);
char *vmd_decode_sjis(const uint8_t *data, size_t maxLen);
#endif
