#ifndef MMDC_SKIN_H
#define MMDC_SKIN_H
#include "mmdc_rig.h"
typedef struct Skinner { const PmxModel *model; Vec3 *morphPos; float *data; int vertexCount; } Skinner;
void skinner_init(Skinner *s, const PmxModel *m);
void skinner_free(Skinner *s);
void skinner_update(Skinner *s, const float *morphWeights, int weightCount, const Rig *rig);
#endif
