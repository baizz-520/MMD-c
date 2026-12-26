#include "mmdc_rig.h"
#include "mmdc_common.h"

typedef struct RigEdge { int from, to; } RigEdge;

void rig_init(Rig *r, const PmxModel *m) {
    memset(r, 0, sizeof *r); r->model = m; int n = m->boneCount; r->n = n;
    r->localRot = (Quat *)mc_xcalloc((size_t)(n ? n : 1) * sizeof(Quat)); r->grantRot = (Quat *)mc_xcalloc((size_t)(n ? n : 1) * sizeof(Quat));
    r->finalLocalRot = (Quat *)mc_xcalloc((size_t)(n ? n : 1) * sizeof(Quat)); r->globalRot = (Quat *)mc_xcalloc((size_t)(n ? n : 1) * sizeof(Quat));
    r->localTrans = (Vec3 *)mc_xcalloc((size_t)(n ? n : 1) * sizeof(Vec3)); r->globalPos = (Vec3 *)mc_xcalloc((size_t)(n ? n : 1) * sizeof(Vec3));
    r->ikEnabled = (uint8_t *)mc_xmalloc((size_t)(n ? n : 1)); r->order = (int *)mc_xmalloc((size_t)(n ? n : 1) * sizeof(int)); r->ikBones = (int *)mc_xmalloc((size_t)(n ? n : 1) * sizeof(int));
    rig_reset(r);
}
void rig_free(Rig *r) { if (!r) return; free(r->order); free(r->ikBones); free(r->localRot); free(r->grantRot); free(r->finalLocalRot); free(r->globalRot); free(r->localTrans); free(r->globalPos); free(r->ikEnabled); memset(r, 0, sizeof *r); }

static void rig_compute_order(Rig *r) {
    const PmxModel *m = r->model; int n = r->n; r->orderCount = 0; r->ikCount = 0;
    int *indeg = (int *)mc_xcalloc((size_t)(n ? n : 1) * sizeof(int));
    RigEdge *edges = NULL; int ec = 0, cap = 0;
    for (int i = 0; i < n; ++i) {
        const PmxBone *b = &m->bones[i];
        if (b->hasIk) r->ikBones[r->ikCount++] = i;
        if (b->parent >= 0 && b->parent < n && b->parent != i) { RigEdge e = { b->parent, i }; MC_PUSH(edges, ec, cap, e, RigEdge); indeg[i]++; }
        if (b->hasInherit && (b->flags & 0x0180) && b->inheritParent >= 0 && b->inheritParent < n && b->inheritParent != i) { RigEdge e = { b->inheritParent, i }; MC_PUSH(edges, ec, cap, e, RigEdge); indeg[i]++; }
    }
    int *ready = (int *)mc_xmalloc((size_t)(n ? n : 1) * sizeof(int)); int rn = 0;
    for (int i = 0; i < n; ++i) if (indeg[i] == 0) ready[rn++] = i;
    // Min-heap via simple selection keeps PMX order; n is small enough in practice.
    while (rn > 0) {
        int best = 0; for (int i = 1; i < rn; ++i) if (ready[i] < ready[best]) best = i;
        int u = ready[best]; ready[best] = ready[--rn]; r->order[r->orderCount++] = u;
        for (int e = 0; e < ec; ++e) if (edges[e].from == u) { int v = edges[e].to; if (--indeg[v] == 0) ready[rn++] = v; }
    }
    if (r->orderCount < n) { uint8_t *seen = (uint8_t *)mc_xcalloc((size_t)n); for (int i = 0; i < r->orderCount; ++i) seen[r->order[i]] = 1; for (int i = 0; i < n; ++i) if (!seen[i]) r->order[r->orderCount++] = i; free(seen); }
    free(ready); free(indeg); free(edges);
}
void rig_reset(Rig *r) {
    int n = r->n;
    for (int i = 0; i < n; ++i) { r->localRot[i] = q_ident(); r->grantRot[i] = q_ident(); r->finalLocalRot[i] = q_ident(); r->localTrans[i] = v3_zero(); r->globalPos[i] = v3_zero(); r->globalRot[i] = q_ident(); r->ikEnabled[i] = 1; }
    rig_compute_order(r); rig_recompute(r);
}
void rig_set_local_rotation(Rig *r, int b, Quat q) { if (b >= 0 && b < r->n) r->localRot[b] = q_normalize(q); }
void rig_set_local_translation(Rig *r, int b, Vec3 t) { if (b >= 0 && b < r->n) r->localTrans[b] = t; }
void rig_set_ik_enabled(Rig *r, int ikBone, int en) { if (ikBone >= 0 && ikBone < r->n && r->model->bones[ikBone].hasIk) r->ikEnabled[ikBone] = en ? 1 : 0; }
int rig_ik_enabled(const Rig *r, int b) { return b >= 0 && b < r->n && r->ikEnabled[b] != 0; }

void rig_recompute(Rig *r) {
    const PmxModel *m = r->model; int n = r->n;
    for (int oi = 0; oi < r->orderCount; ++oi) {
        int idx = r->order[oi]; const PmxBone *b = &m->bones[idx];
        Quat own = r->localRot[idx]; Vec3 trans = r->localTrans[idx]; Quat grant = q_ident();
        if (b->hasInherit && b->inheritParent >= 0 && b->inheritParent < n) {
            if (b->flags & 0x0100) { grant = q_slerp(q_ident(), r->finalLocalRot[b->inheritParent], b->inheritRate); own = q_mul(own, grant); }
            if (b->flags & 0x0200) trans = v3_add(trans, v3_mul(r->localTrans[b->inheritParent], b->inheritRate));
        }
        r->grantRot[idx] = grant; r->finalLocalRot[idx] = q_normalize(own);
        int p = b->parent;
        if (p < 0 || p >= n) { r->globalRot[idx] = r->finalLocalRot[idx]; r->globalPos[idx] = v3_add(b->position, trans); }
        else {
            r->globalRot[idx] = q_normalize(q_mul(r->globalRot[p], r->finalLocalRot[idx]));
            Vec3 off = v3_sub(b->position, m->bones[p].position);
            r->globalPos[idx] = v3_add(r->globalPos[p], q_rot(r->globalRot[p], v3_add(off, trans)));
        }
    }
}
void rig_solve_fk(Rig *r) { rig_recompute(r); }
void rig_solve_ik(Rig *r) {
    const PmxModel *m = r->model; int n = r->n;
    for (int ii = 0; ii < r->ikCount; ++ii) {
        int ikIdx = r->ikBones[ii]; if (!r->ikEnabled[ikIdx]) continue;
        const PmxBone *ik = &m->bones[ikIdx]; if (ik->ikTarget < 0 || ik->ikTarget >= n) continue;
        int target = ik->ikTarget; Vec3 goal = r->globalPos[ikIdx];
        int loops = ik->ikLoopCount > 1 ? ik->ikLoopCount : 1;
        float maxStep = ik->ikLimit > 0 ? (ik->ikLimit < MC_PI ? ik->ikLimit : MC_PI) : MC_PI;
        for (int iter = 0; iter < loops; ++iter) {
            Vec3 miss = v3_sub(goal, r->globalPos[target]); if (v3_dot(miss, miss) < 1e-8f) break;
            int moved = 0;
            for (int li_i = 0; li_i < ik->ikLinkCount; ++li_i) {
                const PmxIkLink *link = &ik->ikLinks[li_i]; int li = link->bone; if (li < 0 || li >= n || li == ikIdx) continue;
                Vec3 lp = r->globalPos[li]; Vec3 cur = v3_sub(r->globalPos[target], lp), wanted = v3_sub(goal, lp);
                float cl = v3_len(cur), wl = v3_len(wanted); if (cl < 1e-5f || wl < 1e-5f) continue;
                float cosA = mc_clampf(v3_dot(cur, wanted) / (cl * wl), -1, 1); float ang = acosf(cosA); if (ang < 1e-5f) continue;
                Vec3 axis = v3_cross(cur, wanted); float al = v3_len(axis); if (al < 1e-7f) axis = v3(1, 0, 0); else axis = v3_mul(axis, 1.0f / al);
                float step = ang < maxStep ? ang : maxStep; Quat delta = q_axis_angle(axis, step); Quat newG = q_normalize(q_mul(delta, r->globalRot[li]));
                int p = m->bones[li].parent; Quat fl = (p >= 0 && p < n) ? q_normalize(q_mul(q_conj(r->globalRot[p]), newG)) : newG;
                Quat own = q_normalize(q_mul(fl, q_conj(r->grantRot[li])));
                if (link->hasLimit) {
                    Vec3 e = q_to_euler_xyz(own); e.x = mc_clampf(e.x, link->limitMin.x, link->limitMax.x); e.y = mc_clampf(e.y, link->limitMin.y, link->limitMax.y); e.z = mc_clampf(e.z, link->limitMin.z, link->limitMax.z); own = q_from_euler_xyz(e);
                }
                r->localRot[li] = own; rig_recompute(r); moved = 1;
            }
            if (!moved) break;
        }
    }
}
void rig_update(Rig *r) { rig_recompute(r); rig_solve_ik(r); }
float rig_ik_error(const Rig *r, int ikBone) { if (ikBone < 0 || ikBone >= r->n) return 0; const PmxBone *b = &r->model->bones[ikBone]; if (!b->hasIk || b->ikTarget < 0 || b->ikTarget >= r->n) return 0; return v3_len(v3_sub(r->globalPos[b->ikTarget], r->globalPos[ikBone])); }
int rig_find_bone(const Rig *r, const char *name) { for (int i = 0; i < r->n; ++i) if (strcmp(r->model->bones[i].name, name) == 0 || (r->model->bones[i].nameEn && strcmp(r->model->bones[i].nameEn, name) == 0)) return i; return -1; }
void rig_set_global_pose(Rig *r, int bone, Vec3 gp, Quat gr_) {
    if (bone < 0 || bone >= r->n) return; const PmxBone *b = &r->model->bones[bone]; Quat gr = q_normalize(gr_); int p = b->parent; Quat fl; Vec3 trans;
    if (p >= 0 && p < r->n) { fl = q_normalize(q_mul(q_conj(r->globalRot[p]), gr)); Vec3 rest = v3_sub(b->position, r->model->bones[p].position); Vec3 localFull = q_rot(q_conj(r->globalRot[p]), v3_sub(gp, r->globalPos[p])); trans = v3_sub(localFull, rest); }
    else { fl = gr; trans = v3_sub(gp, b->position); }
    r->localRot[bone] = q_normalize(q_mul(fl, q_conj(r->grantRot[bone]))); r->localTrans[bone] = trans; r->finalLocalRot[bone] = fl; r->globalRot[bone] = gr; r->globalPos[bone] = gp;
}
