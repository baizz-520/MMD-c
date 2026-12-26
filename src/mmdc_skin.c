#include "mmdc_skin.h"
#include "mmdc_common.h"

void skinner_init(Skinner *s, const PmxModel *m) { s->model = m; s->vertexCount = m->vertexCount; s->morphPos = (Vec3 *)mc_xcalloc((size_t)(m->vertexCount ? m->vertexCount : 1) * sizeof(Vec3)); s->data = (float *)mc_xcalloc((size_t)(m->vertexCount ? m->vertexCount : 1) * 8 * sizeof(float)); }
void skinner_free(Skinner *s) { free(s->morphPos); free(s->data); memset(s, 0, sizeof *s); }

void skinner_update(Skinner *s, const float *weights, int weightCount, const Rig *rig) {
    const PmxModel *m = s->model; int n = m->vertexCount;
    for (int i = 0; i < n; ++i) s->morphPos[i] = m->vertices[i].position;
    for (int mi = 0; mi < m->morphCount && mi < weightCount; ++mi) {
        float w = mc_clampf(weights[mi], 0, 1); if (w == 0 || m->morphs[mi].type != 1) continue;
        for (int k = 0; k < m->morphs[mi].vertexCount; ++k) { const PmxVertMorphOffset *o = &m->morphs[mi].vertexOffsets[k]; if (o->vertexIndex >= (uint32_t)n) continue; Vec3 *p = &s->morphPos[o->vertexIndex]; p->x += o->offset.x * w; p->y += o->offset.y * w; p->z += o->offset.z * w; }
    }
    for (int i = 0; i < n; ++i) {
        const PmxVertex *v = &m->vertices[i]; Vec3 p = s->morphPos[i]; Vec3 restN = v->normal; Vec3 outP = v3_zero(), outN = v3_zero(); float wsum = 0;
        int cnt = v->weightType == 0 ? 1 : ((v->weightType == 2 || v->weightType == 4) ? 4 : 2);
        for (int k = 0; k < cnt; ++k) {
            float w = v->weights[k]; if (w == 0) continue; int b = v->bones[k]; if (b < 0 || b >= m->boneCount || b >= rig->n) continue;
            Vec3 sp = v3_add(rig->globalPos[b], q_rot(rig->globalRot[b], v3_sub(p, m->bones[b].position)));
            Vec3 sn = q_rot(rig->globalRot[b], restN); outP = v3_add(outP, v3_mul(sp, w)); outN = v3_add(outN, v3_mul(sn, w)); wsum += w;
        }
        if (wsum > 1e-8f) { float inv = 1.0f / wsum; outP = v3_mul(outP, inv); outN = v3_mul(outN, inv); } else { outP = p; outN = restN; }
        float nl = v3_len(outN); if (nl > 1e-8f) outN = v3_mul(outN, 1.0f / nl);
        float *d = &s->data[(size_t)i * 8]; d[0] = outP.x; d[1] = outP.y; d[2] = outP.z; d[3] = outN.x; d[4] = outN.y; d[5] = outN.z; d[6] = v->uv.x; d[7] = v->uv.y;
    }
}
