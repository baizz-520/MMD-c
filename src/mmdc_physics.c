/* mmdc_physics.c - pure C11 secondary motion.
 * Ported architecture from the Robin-in-C spring solver (motion_spring.c) + MMD damping semantics:
 * particles are the state (Verlet + pull + hard rest-length + capsule/box contacts with
 * previous-frame awareness); bone rotations are FITTED from particle directions each frame
 * (rotation_between), so no angular velocity feedback exists and contact cannot inject energy.
 * Mode0 bodies stay kinematic colliders; welded satellites follow their host. */
#include "mmdc_physics.h"
#include "mmdc_common.h"
#include <limits.h>

static float vlen(Vec3 v) { return sqrtf(v3_dot(v, v)); }
static int vfinite(Vec3 v) { return isfinite(v.x) && isfinite(v.y) && isfinite(v.z); }
static int qfinite(Quat q) { return isfinite(q.x) && isfinite(q.y) && isfinite(q.z) && isfinite(q.w); }

/* Rotation taking direction a to direction b (Robin rotation_between, quaternion form). */
static Quat rot_between(Vec3 a, Vec3 b) {
    float na = vlen(a), nb = vlen(b);
    if (na < 1e-8f || nb < 1e-8f) return q_ident();
    Vec3 u = v3_mul(a, 1.0f / na), v = v3_mul(b, 1.0f / nb);
    float c = v3_dot(u, v);
    if (c > 1.0f - 1e-6f) return q_ident();
    if (c < -1.0f + 1e-6f) {
        Vec3 ax = fabsf(u.x) < 0.9f ? v3_cross(u, v3(1, 0, 0)) : v3_cross(u, v3(0, 0, 1));
        float l = vlen(ax);
        if (l < 1e-6f) return q_ident();
        return q_axis_angle(v3_mul(ax, 1.0f / l), 3.14159265f);
    }
    Vec3 ax = v3_cross(u, v);
    float l = vlen(ax);
    if (l < 1e-7f) return q_ident();
    return q_axis_angle(v3_mul(ax, 1.0f / l), acosf(c));
}

/* legacy heuristic classifier (kept disabled: spring_class + classify_particle replace it) */
#if 0
static int body_kind_bit(const PhysicsWorld *w, const PhysicsBody *b) {
    if (b->boneIndex < 0 || b->boneIndex >= w->model->boneCount) return 4;
    const char *n = w->model->bones[b->boneIndex].name;
    if (strstr(n, "Hair")) return 1;
    if (strstr(n, "pj_") || strstr(n, "pf_") || strstr(n, "Bone_Let")) return 2;
    if (strstr(n, "x_") || strstr(n, "ArmLets")) return 8;
    return 4;
}
#endif

int physics_mask_collides(const PhysicsBody *a, const PhysicsBody *b) { return (a->nonCollisionMask & (1u << (b->group & 15))) && (b->nonCollisionMask & (1u << (a->group & 15))); }

/* legacy whole-rigid-body collision helpers (disabled). Using the authored MMD box / fat capsule
 * as a hard position-projected collider punched cloth metres away and made hair shiver; the
 * solver now collides thin per-particle spheres instead (see collide / particle_contact_radius). */
#if 0
/* Closest points between two line segments (Ericson, Real-Time Collision Detection). */
static void closest_seg_seg(Vec3 p0, Vec3 p1, Vec3 q0, Vec3 q1, float *outS, float *outT, Vec3 *outC1, Vec3 *outC2) {
    Vec3 d1 = v3_sub(p1, p0), d2 = v3_sub(q1, q0), r = v3_sub(p0, q0);
    float a = v3_dot(d1, d1), e = v3_dot(d2, d2), f = v3_dot(d2, r);
    float s = 0, t = 0; const float eps = 1e-12f;
    if (a <= eps && e <= eps) { s = t = 0; }
    else if (a <= eps) { t = mc_clampf(f / e, 0, 1); }
    else {
        float c = v3_dot(d1, r);
        if (e <= eps) { s = mc_clampf(-c / a, 0, 1); t = 0; }
        else {
            float b = v3_dot(d1, d2), denom = a * e - b * b;
            s = denom > eps ? mc_clampf((b * f - c * e) / denom, 0, 1) : 0;
            t = (b * s + f) / e;
            if (t < 0) { t = 0; s = mc_clampf(-c / a, 0, 1); }
            else if (t > 1) { t = 1; s = mc_clampf((b - c) / a, 0, 1); }
        }
    }
    if (outS) *outS = s; if (outT) *outT = t;
    if (outC1) *outC1 = v3_add(p0, v3_mul(d1, s));
    if (outC2) *outC2 = v3_add(q0, v3_mul(d2, t));
}
#endif /* legacy closest_seg_seg */

/* Distance from an oriented box to a capsule segment (bidirectional sampling: segment samples
 * vs exact box-point clamp, box samples vs exact segment point). Returns surface distance
 * (0 = overlapping). *nBox = unit direction the box moves to separate; points = closest features.
 * Active use: the back-hair vs garment clearance pass (hair_cloth_clearance), not whole-body
 * collision projection. */
static float box_seg_contact_p(Vec3 pos, Quat ori, Vec3 half, Vec3 s0, Vec3 s1, Vec3 *nBox, Vec3 *boxPt, Vec3 *segPt) {
    float best = 1e30f;
    Vec3 bb = v3_zero(), bs = v3_zero(), nLocal = v3_zero(); int inside = 0;
    Quat inv = q_conj(ori);
    Vec3 dseg = v3_sub(s1, s0); float dd = v3_dot(dseg, dseg);
    int NS = 10;
    for (int i = 0; i <= NS; ++i) {
        Vec3 pt = v3_add(s0, v3_mul(dseg, (float)i / (float)NS));
        Vec3 local = q_rot(inv, v3_sub(pt, pos));
        Vec3 q = v3(mc_clampf(local.x, -half.x, half.x), mc_clampf(local.y, -half.y, half.y), mc_clampf(local.z, -half.z, half.z));
        if (q.x == local.x && q.y == local.y && q.z == local.z) {
            float dx = half.x - fabsf(local.x), dy = half.y - fabsf(local.y), dz = half.z - fabsf(local.z);
            float mn = dx; int axis = 0;
            if (dy < mn) { mn = dy; axis = 1; }
            if (dz < mn) { mn = dz; axis = 2; }
            float sign = axis == 0 ? (local.x >= 0 ? 1.0f : -1.0f) : axis == 1 ? (local.y >= 0 ? 1.0f : -1.0f) : (local.z >= 0 ? 1.0f : -1.0f);
            nLocal = axis == 0 ? v3(sign, 0, 0) : axis == 1 ? v3(0, sign, 0) : v3(0, 0, sign);
            Vec3 faceLocal = local; if (axis == 0) faceLocal.x = nLocal.x * half.x; else if (axis == 1) faceLocal.y = nLocal.y * half.y; else faceLocal.z = nLocal.z * half.z;
            bb = v3_add(pos, q_rot(ori, faceLocal));
            bs = pt; inside = 1; best = 0.0f;
            break;
        }
        float d = vlen(v3_sub(local, q));
        if (d < best) { best = d; bb = v3_add(pos, q_rot(ori, q)); bs = pt; }
    }
    if (!inside) {
        static const float OFF[14][3] = { {1,1,1},{1,1,-1},{1,-1,1},{1,-1,-1},{-1,1,1},{-1,1,-1},{-1,-1,1},{-1,-1,-1},{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1} };
        for (int i = 0; i < 14; ++i) {
            Vec3 p = v3_add(pos, q_rot(ori, v3(OFF[i][0] * half.x, OFF[i][1] * half.y, OFF[i][2] * half.z)));
            float t = dd > 1e-12f ? mc_clampf(v3_dot(v3_sub(p, s0), dseg) / dd, 0, 1) : 0;
            Vec3 proj = v3_add(s0, v3_mul(dseg, t));
            float d = vlen(v3_sub(p, proj));
            if (d < best) { best = d; bb = p; bs = proj; }
        }
    }
    if (nBox) {
        if (inside) *nBox = v3_neg(q_rot(ori, nLocal));
        else {
            Vec3 d = v3_sub(bb, bs); float l = vlen(d);
            *nBox = l > 1e-6f ? v3_mul(d, 1.0f / l) : v3(0, 1, 0);
        }
    }
    if (boxPt) *boxPt = bb;
    if (segPt) *segPt = bs;
    return best;
}

static void rebuild_colliders(PhysicsWorld *w) {
    w->colliderCount = 0;
    for (int i = 0; i < w->bodyCount; ++i) {
        PhysicsBody *b = &w->bodies[i]; if (!pb_kinematic(b)) continue;
        Collider c; memset(&c, 0, sizeof c); c.bodyIndex = i;
        /* kinematic body position is already the rigid-body CENTRE (set in sync), so use it
         * directly - adding the bone->centre offset again would double-count it. */
        c.center = b->position;
        if (b->shape == 0) c.radius = b->size.x;
        else if (b->shape == 2) { c.radius = b->size.x; c.axisHalf = q_rot(b->orientation, v3(0, b->size.y * 0.5f, 0)); }
        else { c.radius = fmaxf(b->size.x, b->size.z); c.axisHalf = q_rot(b->orientation, v3(0, b->size.y * 0.5f, 0)); }
        MC_PUSH(w->colliders, w->colliderCount, w->colliderCap, c, Collider);
    }
}

/* During the solve, kinematic colliders must track the pose the solver is actually producing:
 * Mode0 bodies follow the baked pose of their bone, and welded satellites follow their host. */
#if 0
static void refresh_collider_pose(PhysicsWorld *w) {
    (void)w;
}
#endif

/* ---------- particle chain construction (init) ---------- */
static int part_is_dyn(const PhysicsBody *b) { return !pb_kinematic(b) && b->invMass > 0 && b->boneIndex >= 0; }

/* ---- spring classes ----------------------------------------------------------------
 * Values follow the upstream Robin pack (springs.PARAMS groups, read from web/assets/
 * robin.pack): per SUBSTEP pull / bend / keep, gravity multiplier and cone angle whose
 * max deviation is 2*rest*sin(cone/2).  Upstream pack numbers are metres; this viewer's
 * PMX units are ~10x larger, so gravity keeps the same gravityY scale and gravK is the
 * group gravity relative to 9.8 m/s^2 (sleeves 4, wings 3, hair/skirt/ribbon 9.8). */
enum { PG_HAIR = 0, PG_BANGS, PG_SKIRT, PG_RIBBON, PG_SLEEVE, PG_WING, PG_BOWTIE, PG_EARRING, PG_CLOTH };
typedef struct SpringClass { float pull, bend, gravK, coneDeg; } SpringClass;
static SpringClass spring_class(int g) {
    switch (g) {
    case PG_HAIR:    { SpringClass c = { 0.0305f, 0.1633f, 1.0f,   40.0f }; return c; }
    case PG_BANGS:   { SpringClass c = { 0.078f,  0.0f,    0.0f,   20.0f }; return c; } /* fixed braids: pure follow */
    case PG_SKIRT:   { SpringClass c = { 0.0408f, 0.0f,    1.0f,  100.0f }; return c; }
    case PG_RIBBON:  { SpringClass c = { 0.0202f, 0.0f,    1.0f,   60.0f }; return c; }
    /* Sleeves: upstream uses cone 25 deg on its thin sleeve strips. This model's sleeves are a
     * deep multi-bone box hierarchy; 25 deg per joint accumulated to 40-58 deg at the cuff and
     * folded the outer sleeve into a sharp flap across the skirt (seen at 2.57 s). 6 deg keeps
     * the authored drape silhouette while the sleeve still follows arm motion and gravity. */
    case PG_SLEEVE:  { SpringClass c = { 0.1056f, 0.0f,    0.408f, 6.0f }; return c; }
    case PG_WING:    { SpringClass c = { 0.1056f, 0.0f,    0.306f, 20.0f }; return c; }
    case PG_BOWTIE:  { SpringClass c = { 0.1056f, 0.0f,    0.408f, 25.0f }; return c; }
    case PG_EARRING: { SpringClass c = { 0.0253f, 0.0f,    1.0f,   60.0f }; return c; }
    default:         { SpringClass c = { 0.0408f, 0.0f,    1.0f,   80.0f }; return c; }
    }
}
static int classify_particle(const PhysicsWorld *w, const PhysicsBody *b) {
    const char *n = (b->boneIndex >= 0 && b->boneIndex < w->model->boneCount) ? w->model->bones[b->boneIndex].name : "";
    if (!n || !n[0]) return PG_CLOTH;
    if (strstr(n, "Hair")) return b->hairFixed ? PG_BANGS : PG_HAIR;
    if (strstr(n, "qf_")) return PG_HAIR;          /* front side locks */
    if (strstr(n, "Q_") || strstr(n, "qd_")) return PG_SKIRT;
    if (strstr(n, "右x_") || strstr(n, "左x_")) return PG_SLEEVE;
    if (strstr(n, "F_") || strstr(n, "F2_")) return PG_RIBBON;
    if (strstr(n, "pj_") || strstr(n, "pf_")) return PG_RIBBON;  /* hanging drapes */
    if (strstr(n, "ArmLets")) return PG_BOWTIE;
    if (strstr(n, "Let")) return PG_WING;
    if (strstr(n, "Amulet") || strstr(n, "ts_")) return PG_EARRING;
    return PG_CLOTH;
}

static void rest_lengths(PhysicsWorld *w) {
    const PmxModel *m = w->model;
    for (int p = 0; p < w->nPart; ++p) {
        int b = w->pBone[p], par = w->pPar[p];
        if (par < 0) { w->pRestLen[p] = 0.0f; w->pMaxlen[p] = 0.0f; continue; }
        Vec3 a, c;
        if (w->pIsTail[p]) a = v3(m->bones[b].position.x + w->tailLoc[b][0], m->bones[b].position.y + w->tailLoc[b][1], m->bones[b].position.z + w->tailLoc[b][2]);
        else a = m->bones[b].position;
        int pb = w->pBone[par];
        if (w->pIsTail[par]) c = v3(m->bones[pb].position.x + w->tailLoc[pb][0], m->bones[pb].position.y + w->tailLoc[pb][1], m->bones[pb].position.z + w->tailLoc[pb][2]);
        else c = m->bones[pb].position;
        float rl = vlen(v3_sub(a, c));
        w->pRestLen[p] = rl;
        /* Robin cone leash: the particle may deviate from the animated rest offset by at most
         * the chord 2*rest*sin(cone/2). Without it the old 3*rest+0.05 safety net let strands
         * wander metres away from the coiffure - the visible "hair flying wild". Tail particles
         * are direction endpoints: they get the same leash as the strand they steer. */
        float coneDeg = w->pCone ? w->pCone[p] : spring_class(w->pGroup ? w->pGroup[p] : PG_CLOTH).coneDeg;
        float half = 0.5f * coneDeg * 3.14159265f / 180.0f;
        float chord = 2.0f * rl * sinf(half);
        w->pMaxlen[p] = chord;
        if (w->pMaxlen[p] < 1e-4f) w->pMaxlen[p] = 1e-4f;
        { const char *nc = getenv("MMDCPP_NOCONE"); if (nc && atoi(nc)) w->pMaxlen[p] = rl * 3.0f + 0.05f; }
    }
}

static int build_particles(PhysicsWorld *w, char *info, size_t infoCap) {
    const PmxModel *m = w->model;
    int nbm = m->boneCount, nb = w->bodyCount;
    int *body_of_bone = (int *)mc_xcalloc((size_t)(nbm ? nbm : 1) * sizeof(int));
    for (int i = 0; i < nbm; ++i) body_of_bone[i] = -1;
    uint8_t *hasPart = (uint8_t *)mc_xcalloc((size_t)(nb ? nb : 1));
    for (int i = 0; i < nb; ++i) {
        PhysicsBody *b = &w->bodies[i];
        if (!part_is_dyn(b) || w->absorbedBy[i] >= 0) continue;
        hasPart[i] = 1;
        if (body_of_bone[b->boneIndex] < 0) body_of_bone[b->boneIndex] = i;
    }
    /* parent body: BONE HIERARCHY ONLY. PMX joint graphs are not trees - this model's joints
     * cross-link sibling ribbons (右F_0_1 -> 左F_0_1), chain skirt waist rings in a cycle and
     * hang skirt extensions off the same ring - walking them glued unrelated components into
     * one 30-deep chain, so hard rest-length constraints catapulted particles metres away on
     * the first step. The bone hierarchy is the only structure that matches how the mesh is
     * skinned: each dynamic rigid body follows exactly its bone, whose parent chain is the
     * real strand. (Robin's pack carries a pre-baked particle_parent for the same reason.) */
    int *par_body = (int *)mc_xcalloc((size_t)(nb ? nb : 1) * sizeof(int));
    for (int i = 0; i < nb; ++i) par_body[i] = -1;
    for (int i = 0; i < nb; ++i) {
        if (!hasPart[i]) continue;
        int pb = m->bones[w->bodies[i].boneIndex].parent;
        while (pb >= 0 && pb < nbm) {
            int cand = body_of_bone[pb];
            if (cand >= 0 && hasPart[cand] && cand != i) { par_body[i] = cand; break; }
            pb = m->bones[pb].parent;
        }
    }
    /* cycle guard: walk up with a step budget, break cycles to root */
    for (int i = 0; i < nb; ++i) {
        if (!hasPart[i]) continue;
        int cur = par_body[i], steps = 0;
        while (cur >= 0 && steps++ < nb) { if (cur == i) { par_body[i] = -1; break; } cur = par_body[cur]; }
        if (steps >= nb) par_body[i] = -1;
    }
    /* children lists (bodies) */
    int *kcnt = (int *)mc_xcalloc((size_t)(nb ? nb : 1) * sizeof(int));
    for (int i = 0; i < nb; ++i) if (hasPart[i] && par_body[i] >= 0) kcnt[par_body[i]]++;
    w->kidsOff = (int *)mc_xcalloc((size_t)(nb + 1) * sizeof(int));
    for (int i = 0; i < nb; ++i) w->kidsOff[i + 1] = w->kidsOff[i] + kcnt[i];
    w->kids = (int *)mc_xcalloc((size_t)(nb ? nb : 1) * sizeof(int));
    int *kfill = (int *)mc_xcalloc((size_t)(nb + 1) * sizeof(int));
    memcpy(kfill, w->kidsOff, (size_t)(nb + 1) * sizeof(int));
    for (int i = 0; i < nb; ++i) if (hasPart[i] && par_body[i] >= 0) w->kids[kfill[par_body[i]]++] = i;
    free(kfill); free(kcnt);

    /* particle slots: DFS preorder from roots (parents before children => par[p] < p) */
    int cap = 2 * nb + 8;
    int32_t *pPar = (int32_t *)mc_xcalloc((size_t)cap * sizeof(int32_t));
    int32_t *pBone = (int32_t *)mc_xcalloc((size_t)cap * sizeof(int32_t));
    int32_t *pDepth = (int32_t *)mc_xcalloc((size_t)cap * sizeof(int32_t));
    uint8_t *pIsTail = (uint8_t *)mc_xcalloc((size_t)cap);
    uint8_t *pHasGrav = (uint8_t *)mc_xcalloc((size_t)cap);
    uint8_t *pHair = (uint8_t *)mc_xcalloc((size_t)cap);
    float *pDamp = (float *)mc_xcalloc((size_t)cap * sizeof(float));
    float *pPull = (float *)mc_xcalloc((size_t)cap * sizeof(float));
    w->hPart = (int *)mc_xcalloc((size_t)(nb ? nb : 1) * sizeof(int));
    w->tPart = (int *)mc_xcalloc((size_t)(nb ? nb : 1) * sizeof(int));
    for (int i = 0; i < nb; ++i) { w->hPart[i] = -1; w->tPart[i] = -1; }
    w->bodyOfPart = (int *)mc_xcalloc((size_t)cap * sizeof(int));
    w->bodyOfBone = (int *)mc_xcalloc((size_t)(nbm ? nbm : 1) * sizeof(int));
    for (int i = 0; i < nbm; ++i) w->bodyOfBone[i] = -1;

    int np = 0;
    typedef struct { int body, par, depth; } StackEnt;
    StackEnt *stack = (StackEnt *)mc_xmalloc((size_t)(nb + 1) * sizeof(StackEnt));
    int *roots = (int *)mc_xmalloc((size_t)(nb + 1) * sizeof(int));
    int nroots = 0;
    for (int i = 0; i < nb; ++i) if (hasPart[i] && par_body[i] < 0) roots[nroots++] = i;
    for (int ri = 0; ri < nroots; ++ri) {
        int sp = 0;
        stack[sp++] = (StackEnt){ roots[ri], -1, 0 };
        while (sp > 0) {
            StackEnt e = stack[--sp];
            int h = np++;
            pPar[h] = e.par; pBone[h] = w->bodies[e.body].boneIndex; pDepth[h] = e.depth;
            w->bodyOfPart[h] = e.body; w->hPart[e.body] = h; w->bodyOfBone[pBone[h]] = e.body;
            /* leaf => tail particle at the bone tail */
            int leaf = 1;
            for (int k = w->kidsOff[e.body]; k < w->kidsOff[e.body + 1]; ++k) if (hasPart[w->kids[k]]) { leaf = 0; break; }
            if (leaf) {
                int t = np++;
                pPar[t] = h; pBone[t] = pBone[h]; pDepth[t] = e.depth + 1;
                pIsTail[t] = 1; pHasGrav[t] = 0;
                w->bodyOfPart[t] = e.body; w->tPart[e.body] = t;
            } else {
                for (int k = w->kidsOff[e.body + 1] - 1; k >= w->kidsOff[e.body]; --k) {
                    int c = w->kids[k];
                    if (!hasPart[c] || par_body[c] != e.body) continue;
                    stack[sp++] = (StackEnt){ c, h, e.depth + 1 };
                }
            }
        }
    }
    free(stack); free(roots);

    w->nPart = np;
    w->pPar = pPar; w->pBone = pBone; w->pDepth = pDepth; w->pIsTail = pIsTail; w->pHasGrav = pHasGrav;
    w->pHair = pHair;
    w->pDamp = pDamp; w->pPull = pPull;
    w->pMaxlen = (float *)mc_xcalloc((size_t)(np ? np : 1) * sizeof(float));
    w->pRestLen = (float *)mc_xcalloc((size_t)(np ? np : 1) * sizeof(float));
    w->px = (float (*)[3])mc_xcalloc((size_t)(np ? np : 1) * sizeof(float) * 3);
    w->pxp = (float (*)[3])mc_xcalloc((size_t)(np ? np : 1) * sizeof(float) * 3);
    w->pa = (float (*)[3])mc_xcalloc((size_t)(np ? np : 1) * sizeof(float) * 3);
    w->paOld = (float (*)[3])mc_xcalloc((size_t)(np ? np : 1) * sizeof(float) * 3);
    w->pGroup = (uint8_t *)mc_xcalloc((size_t)(np ? np : 1));
    w->pCone = (float *)mc_xcalloc((size_t)(np ? np : 1) * sizeof(float));
    w->pBend = (float *)mc_xcalloc((size_t)(np ? np : 1) * sizeof(float));
    w->pGravK = (float *)mc_xcalloc((size_t)(np ? np : 1) * sizeof(float));
    for (int p = 0; p < np; ++p) w->pGravK[p] = 1.0f;

    /* per-particle params: upstream spring groups (see spring_class) */
    for (int p = 0; p < np; ++p) {
        const PhysicsBody *b = &w->bodies[w->bodyOfPart[p]];
        int g = classify_particle(w, b);
        SpringClass sc = spring_class(g);
        {   /* tuning hooks (per-class pull / cone overrides), inert unless set */
            const char *e;
            if (g == PG_SKIRT) {
                if ((e = getenv("MMDCPP_SKIRTCONE"))) { float v = (float)atof(e); if (v >= 10.0f && v <= 150.0f) sc.coneDeg = v; }
                if ((e = getenv("MMDCPP_PULLSKIRT"))) { float v = (float)atof(e); if (v >= 0.0f && v <= 0.6f) sc.pull = v; }
            } else if (g == PG_HAIR) {
                if ((e = getenv("MMDCPP_PULLHAIR"))) { float v = (float)atof(e); if (v >= 0.005f && v <= 0.6f) sc.pull = v; }
                if ((e = getenv("MMDCPP_HAIRCONE"))) { float v = (float)atof(e); if (v >= 10.0f && v <= 150.0f) sc.coneDeg = v; }
            } else if (g == PG_RIBBON) {
                if ((e = getenv("MMDCPP_PULLRIBBON"))) { float v = (float)atof(e); if (v >= 0.005f && v <= 0.6f) sc.pull = v; }
                if ((e = getenv("MMDCPP_RIBBONCONE"))) { float v = (float)atof(e); if (v >= 10.0f && v <= 150.0f) sc.coneDeg = v; }
            } else if (g == PG_SLEEVE) {
                if ((e = getenv("MMDCPP_PULLSLEEVE"))) { float v = (float)atof(e); if (v >= 0.005f && v <= 0.8f) sc.pull = v; }
                if ((e = getenv("MMDCPP_SLEEVECONE"))) { float v = (float)atof(e); if (v >= 2.0f && v <= 150.0f) sc.coneDeg = v; }
            }
            if ((e = getenv("MMDCPP_ALLCONE"))) { float v = (float)atof(e); if (v >= 5.0f && v <= 150.0f) sc.coneDeg = v; }
            if ((e = getenv("MMDCPP_ALLPULL"))) { float v = (float)atof(e); if (v >= 0.005f && v <= 0.8f) sc.pull = v; }
        }
        w->pGroup[p] = (uint8_t)g;
        w->pCone[p] = sc.coneDeg;
        pDamp[p] = b->linearDamping;
        pHair[p] = (uint8_t)(g == PG_HAIR || g == PG_BANGS);
        pPull[p] = sc.pull;
        pHasGrav[p] = (uint8_t)(sc.gravK > 0.0f);
        w->pGravK[p] = sc.gravK;
        w->pBend[p] = (g == PG_HAIR && pPar[p] >= 0) ? sc.bend : 0.0f;
        if (w->pIsTail[p]) {
            /* The extra tail particle is the DIRECTION ENDPOINT for the rotation fit (upstream
             * bakes the tail particle as a real chain end; here heads are the mass). Keep it a
             * firm follower without gravity so the fitted leaf rotation points at the animated
             * tip instead of sagging from its weak pull. */
            pPull[p] = 0.30f; pHasGrav[p] = 0;
            w->pBend[p] = 0.0f;
        } else if (b->hairFixed) {
            /* front braids: pure animation follow, no gravity, no contacts */
            pPull[p] = 0.35f; pHasGrav[p] = 0;
        }
        { const char *nb = getenv("MMDCPP_NOBEND"); if (nb && atoi(nb)) w->pBend[p] = 0.0f; }
        { const char *tp = getenv("MMDCPP_TAILPULL"); if (tp && w->pIsTail[p]) pPull[p] = (float)atof(tp); }
    }

    /* per-bone/per-body geometry used by sync + bake */
    w->tailLoc = (float (*)[3])mc_xcalloc((size_t)(nbm ? nbm : 1) * sizeof(float) * 3);
    for (int i = 0; i < nbm; ++i) {
        const PmxBone *sb = &m->bones[i];
        if (sb->tailIsBone && sb->tailBone >= 0 && sb->tailBone < nbm) {
            w->tailLoc[i][0] = m->bones[sb->tailBone].position.x - sb->position.x;
            w->tailLoc[i][1] = m->bones[sb->tailBone].position.y - sb->position.y;
            w->tailLoc[i][2] = m->bones[sb->tailBone].position.z - sb->position.z;
        } else { w->tailLoc[i][0] = sb->tailOffset.x; w->tailLoc[i][1] = sb->tailOffset.y; w->tailLoc[i][2] = sb->tailOffset.z; }
    }
    w->boneToCenterRest = (Vec3 *)mc_xcalloc((size_t)(nb ? nb : 1) * sizeof(Vec3));
    w->capAxisRest = (Vec3 *)mc_xcalloc((size_t)(nb ? nb : 1) * sizeof(Vec3));
    for (int i = 0; i < nb; ++i) {
        const PhysicsBody *b = &w->bodies[i];
        if (b->boneIndex < 0 || b->boneIndex >= nbm) continue;
        w->boneToCenterRest[i] = v3_sub(b->restPosition, m->bones[b->boneIndex].position);
        w->capAxisRest[i] = q_rot(b->restOrientation, v3(0, b->size.y * 0.5f, 0));
    }
    w->animPos = (float (*)[3])mc_xcalloc((size_t)(nbm ? nbm : 1) * sizeof(float) * 3);
    w->animRot = (Quat *)mc_xcalloc((size_t)(nbm ? nbm : 1) * sizeof(Quat));
    w->posePos = (float (*)[3])mc_xcalloc((size_t)(nbm ? nbm : 1) * sizeof(float) * 3);
    w->poseRot = (Quat *)mc_xcalloc((size_t)(nbm ? nbm : 1) * sizeof(Quat));
    for (int i = 0; i < nbm; ++i) { w->animRot[i] = q_ident(); w->poseRot[i] = q_ident(); }

    rest_lengths(w);

    int dyn = 0, kin = 0;
    for (int i = 0; i < nb; ++i) { if (pb_kinematic(&w->bodies[i])) kin++; else dyn++; }
    if (info && infoCap) _snprintf(info, infoCap, "particle chains: %d particles (%d bones), %d dynamic, %d kinematic colliders, %d welded satellites", np, nbm - 0, dyn, kin, w->absorbedBy ? 0 : 0);
    free(body_of_bone); free(hasPart); free(par_body);
    return 1;
}

int physics_init(PhysicsWorld *w, const PmxModel *m, char *info, size_t infoCap) {
    memset(w, 0, sizeof *w); const char *s; w->model = m; w->collisionSoftness = 0.22f; w->gravityY = -98.0f; w->iterations = 8; w->angleCleanupPasses = 14; w->collisionEnabled = 1;
    w->mode2CollisionMask = 0; w->mode2MinDepth = 0; w->mode2AngleScale = 1.0f; w->hairCollisionPad = 1.0f; w->mode2HairAngleScale = 2.2f; w->mode2BoxMaxRotPerStep = 0.12f;
    w->hairClothGap = 0.36f; /* 3 cm in real terms (1 cm ~= 0.12 PMX units; 1 unit ~= 8.5-8.7 cm) */
    if ((s = getenv("MMDCPP_HAIRGAP"))) { float v = (float)atof(s); if (v >= -1.0f && v <= 1.0f) w->hairClothGap = v; }
    w->mode2LegMaxRotPerStep = 0.35f; w->mode1SampleScale = 0.94f; w->mode1MaxPush = 0.60f; w->hairCollisionSamples = 5; w->finalCollisionPasses = 2; w->finalCleanupPasses = 10;
    w->mode2HairMaxRotPerStep = 0.15f;
    if ((s = getenv("MMDCPP_ANGCLEAN"))) { int v = atoi(s); if (v >= 0 && v <= 16) w->angleCleanupPasses = v; }
    if ((s = getenv("MMDCPP_NOCOL"))) w->collisionEnabled = (atoi(s) == 0);
    if ((s = getenv("MMDCPP_PHY_ITER"))) { int v = atoi(s); if (v >= 1 && v <= 32) w->iterations = v; }
    if ((s = getenv("MMDCPP_LEGANGMAX"))) { float v = (float)atof(s); if (v >= 0 && v <= 1.5f) w->mode2LegMaxRotPerStep = v; }
    if ((s = getenv("MMDCPP_M1SCALE"))) { float v = (float)atof(s); if (v >= 0.7f && v <= 1.0f) w->mode1SampleScale = v; }
    if ((s = getenv("MMDCPP_M1PUSH"))) { float v = (float)atof(s); if (v >= 0.02f && v <= 0.6f) w->mode1MaxPush = v; }
    if ((s = getenv("MMDCPP_HAIRSAMPLES"))) { int v = atoi(s); if (v == 3 || v == 5) w->hairCollisionSamples = v; }
    if ((s = getenv("MMDCPP_FINALCOL"))) { int v = atoi(s); if (v >= 0 && v <= 8) w->finalCollisionPasses = v; }
    if ((s = getenv("MMDCPP_FINALCLEAN"))) { int v = atoi(s); if (v >= 0 && v <= 16) w->finalCleanupPasses = v; }
    w->finalPositionPasses = 2; if ((s = getenv("MMDCPP_FINALPOS"))) { int v = atoi(s); if (v >= 0 && v <= 16) w->finalPositionPasses = v; }
    w->finalAnchoredPasses = 2; if ((s = getenv("MMDCPP_FINALANCH"))) { int v = atoi(s); if (v >= 0 && v <= 8) w->finalAnchoredPasses = v; }
    if ((s = getenv("MMDCPP_HAIRROT"))) { float v = (float)atof(s); if (v >= 0.01f && v <= 1.0f) w->mode2HairMaxRotPerStep = v; }
    int nb = m->rigidBodyCount; w->bodyCount = nb; w->bodies = (PhysicsBody *)mc_xcalloc((size_t)(nb ? nb : 1) * sizeof(PhysicsBody));
    for (int i = 0; i < nb; ++i) {
        const PmxRigidBody *rb = &m->rigidBodies[i]; PhysicsBody *b = &w->bodies[i];
        b->name = rb->name; b->boneIndex = rb->boneIndex; b->group = rb->group & 15; b->nonCollisionMask = rb->nonCollisionMask; b->shape = rb->shape; b->physicsMode = rb->physicsMode; b->size = rb->size; b->mass = rb->mass;
        b->linearDamping = mc_clampf(rb->linearDamping, 0, 0.999f); b->angularDamping = mc_clampf(rb->angularDamping, 0, 0.999f); b->restitution = rb->restitution; b->friction = rb->friction;
        /* Per-hair animation-follow (Robin-style pull): short front chains track the motion
         * tightly so they do not flail, long strands stay loose so they drift and flow. */
        b->springK = 0;
        if (rb->physicsMode == 2 && rb->name) {
            if (strstr(rb->name, "Hair11")) b->springK = 0.060f;
            else if (strstr(rb->name, "Hair12")) b->springK = 0.035f;
            else if (strstr(rb->name, "Hair13")) b->springK = 0.020f;
            else if (strstr(rb->name, "Hair")) { b->springK = 0.350f; b->hairFixed = 1; }
        }
        b->restPosition = rb->position; b->restOrientation = q_normalize(q_from_euler_xyz(rb->rotation)); b->position = b->restPosition; b->orientation = b->restOrientation;
        float radius = rb->shape == 0 ? rb->size.x : (rb->shape == 2 ? rb->size.x : fmaxf(0.07f, fminf(rb->size.x, fminf(rb->size.y, rb->size.z)) * 0.5f));
        b->collisionRadius = fmaxf(0.05f, radius);
        if (rb->shape == 1) b->collisionBound = sqrtf(rb->size.x * rb->size.x + rb->size.y * rb->size.y + rb->size.z * rb->size.z);
        else if (rb->shape == 2) b->collisionBound = rb->size.x + fabsf(rb->size.y) * 0.5f; else b->collisionBound = rb->size.x;
        if (rb->boneIndex >= 0 && rb->boneIndex < m->boneCount) b->boneToCenterLocal = q_rot(q_conj(b->restOrientation), v3_sub(b->restPosition, m->bones[rb->boneIndex].position));
        if (rb->physicsMode == 0 || rb->mass <= 1e-6f) { b->invMass = 0; b->invInertia = 0; }
        else { b->invMass = 1.0f / rb->mass; float gyration2 = fmaxf(0.01f, 0.4f * radius * radius); b->invInertia = 1.0f / (rb->mass * gyration2); }
    }
    w->targetPos = (Vec3 *)mc_xcalloc((size_t)(nb ? nb : 1) * sizeof(Vec3)); w->targetOri = (Quat *)mc_xcalloc((size_t)(nb ? nb : 1) * sizeof(Quat)); w->hasTarget = (uint8_t *)mc_xcalloc((size_t)(nb ? nb : 1));
    w->collisionShift = (Vec3 *)mc_xcalloc((size_t)(nb ? nb : 1) * sizeof(Vec3));
    w->mode2BoxRotUsed = (float *)mc_xcalloc((size_t)(nb ? nb : 1) * sizeof(float));
    w->mode2LegRotUsed = (float *)mc_xcalloc((size_t)(nb ? nb : 1) * sizeof(float));
    w->mode2HairRotUsed = (float *)mc_xcalloc((size_t)(nb ? nb : 1) * sizeof(float));
    w->collideRot = (Vec3 *)mc_xcalloc((size_t)(nb ? nb : 1) * sizeof(Vec3));
    w->jointRot = (Vec3 *)mc_xcalloc((size_t)(nb ? nb : 1) * sizeof(Vec3));
    for (int i = 0; i < nb; ++i) { w->targetPos[i] = w->bodies[i].restPosition; w->targetOri[i] = w->bodies[i].restOrientation; w->hasTarget[i] = w->bodies[i].invMass > 0 || w->bodies[i].springK > 0; }
    int skipped = 0;
    for (int ji = 0; ji < m->jointCount; ++ji) {
        const PmxJoint *j = &m->joints[ji];
        if (j->rigidA < 0 || j->rigidB < 0 || j->rigidA >= nb || j->rigidB >= nb || j->rigidA == j->rigidB) { skipped++; continue; }
        const PhysicsBody *A = &w->bodies[j->rigidA], *B = &w->bodies[j->rigidB];
        if (A->invMass <= 0 && B->invMass <= 0) { skipped++; continue; }
        JointData jd; memset(&jd, 0, sizeof jd); jd.rigidA = j->rigidA; jd.rigidB = j->rigidB;
        jd.localAnchorA = q_rot(q_conj(A->restOrientation), v3_sub(j->position, A->restPosition)); jd.localAnchorB = q_rot(q_conj(B->restOrientation), v3_sub(j->position, B->restPosition));
        jd.restRelative = q_normalize(q_mul(q_conj(A->restOrientation), B->restOrientation)); jd.rotMin = j->rotMin; jd.rotMax = j->rotMax;
        int anyFree = 0;
        if (jd.rotMin.x > jd.rotMax.x) { jd.rotMin.x = -1e9f; jd.rotMax.x = 1e9f; anyFree = 1; }
        if (jd.rotMin.y > jd.rotMax.y) { jd.rotMin.y = -1e9f; jd.rotMax.y = 1e9f; anyFree = 1; }
        if (jd.rotMin.z > jd.rotMax.z) { jd.rotMin.z = -1e9f; jd.rotMax.z = 1e9f; anyFree = 1; }
        jd.posMin = j->posMin; jd.posMax = j->posMax;
        if (jd.posMin.x > jd.posMax.x) { float t = jd.posMin.x; jd.posMin.x = jd.posMax.x; jd.posMax.x = t; }
        if (jd.posMin.y > jd.posMax.y) { float t = jd.posMin.y; jd.posMin.y = jd.posMax.y; jd.posMax.y = t; }
        if (jd.posMin.z > jd.posMax.z) { float t = jd.posMin.z; jd.posMin.z = jd.posMax.z; jd.posMax.z = t; }
        jd.restJointOri = q_normalize(q_from_euler_xyz(j->rotation));
        int widePos = jd.posMin.x <= -40 && jd.posMax.x >= 40 && jd.posMin.y <= -40 && jd.posMax.y >= 40 && jd.posMin.z <= -40 && jd.posMax.z >= 40;
        int allFree = jd.rotMin.x <= -1e8f && jd.rotMin.y <= -1e8f && jd.rotMin.z <= -1e8f; jd.skip = widePos && allFree;
        int zeroPos = jd.posMin.x == 0 && jd.posMin.y == 0 && jd.posMin.z == 0 && jd.posMax.x == 0 && jd.posMax.y == 0 && jd.posMax.z == 0;
        int zeroRot = jd.rotMin.x == 0 && jd.rotMin.y == 0 && jd.rotMin.z == 0 && jd.rotMax.x == 0 && jd.rotMax.y == 0 && jd.rotMax.z == 0;
        float springMax = fmaxf(fmaxf(fmaxf(fabsf(j->springPos.x), fabsf(j->springPos.y)), fmaxf(fabsf(j->springPos.z), fabsf(j->springRot.x))), fmaxf(fabsf(j->springRot.y), fabsf(j->springRot.z)));
        jd.weldCandidate = A->physicsMode == 2 && B->physicsMode == 1 && zeroPos && zeroRot && springMax >= 1000;
        MC_PUSH(w->joints, w->jointCount, w->jointCap, jd, JointData);
        (void)anyFree; (void)zeroRot;
    }
    w->absorbedBy = (int *)mc_xmalloc((size_t)(nb ? nb : 1) * sizeof(int)); for (int i = 0; i < nb; ++i) w->absorbedBy[i] = -1;
    int *deg = (int *)mc_xcalloc((size_t)(nb ? nb : 1) * sizeof(int));
    for (int i = 0; i < w->jointCount; ++i) if (!w->joints[i].skip) { deg[w->joints[i].rigidA]++; deg[w->joints[i].rigidB]++; }
    uint8_t *hosting = (uint8_t *)mc_xcalloc((size_t)(nb ? nb : 1));
    int nWeld = 0;
    for (int i = 0; i < w->jointCount; ++i) {
        JointData *jd = &w->joints[i]; if (!jd->weldCandidate || jd->skip) continue;
        int ai = jd->rigidA, bi = jd->rigidB;
        if (ai < 0 || bi < 0 || hosting[ai] || w->absorbedBy[ai] >= 0 || w->absorbedBy[bi] >= 0 || deg[bi] != 1) continue;
        PhysicsBody *A = &w->bodies[ai], *B = &w->bodies[bi]; if (A->invMass <= 0 || A->invInertia <= 0 || B->invMass <= 0 || B->invInertia <= 0) continue;
        CounterWeight cw; memset(&cw, 0, sizeof cw); cw.bodyA = ai; cw.bodyB = bi; cw.massB = 1.0f / B->invMass;
        cw.localOffset = q_rot(q_conj(A->restOrientation), v3_sub(B->restPosition, A->restPosition)); cw.restRelative = q_normalize(q_mul(q_conj(A->restOrientation), B->restOrientation));
        cw.totalInertia = 1.0f / A->invInertia + 1.0f / B->invInertia + cw.massB * v3_dot(cw.localOffset, cw.localOffset);
        MC_PUSH(w->counterWeights, w->counterCount, w->counterCap, cw, CounterWeight); hosting[ai] = 1; w->absorbedBy[bi] = ai; jd->skip = 1; nWeld++;
    }
    free(deg); free(hosting);
    build_particles(w, info, infoCap);
    physics_reset(w);
    if (info && infoCap && info[0]) { size_t ln = strlen(info); _snprintf(info + ln, infoCap > ln ? infoCap - ln : 0, "; %d rigid counterweight welds%s", nWeld, skipped ? " (invalid links skipped)" : ""); }
    return 1;
}

void physics_free(PhysicsWorld *w) {
    if (!w) return;
    free(w->bodies); free(w->joints); free(w->colliders); free(w->targetPos); free(w->targetOri); free(w->hasTarget);
    free(w->collisionShift); free(w->mode2BoxRotUsed); free(w->mode2LegRotUsed); free(w->mode2HairRotUsed);
    free(w->collideRot); free(w->jointRot); free(w->counterWeights); free(w->absorbedBy);
    free(w->pPar); free(w->pBone); free(w->pDepth); free(w->pIsTail); free(w->pHasGrav); free(w->pHair);
    free(w->pDamp); free(w->pPull); free(w->pMaxlen); free(w->pRestLen);
    free(w->px); free(w->pxp); free(w->pa); free(w->paOld);
    free(w->pGroup); free(w->pCone); free(w->pBend); free(w->pGravK);
    free(w->hPart); free(w->tPart); free(w->bodyOfPart); free(w->bodyOfBone);
    free(w->kidsOff); free(w->kids);
    free(w->pairA); free(w->pairB); free(w->pairLen); free(w->pairRest);
    free(w->animPos); free(w->animRot); free(w->posePos); free(w->poseRot);
    free(w->tailLoc); free(w->boneToCenterRest); free(w->capAxisRest); free(w->boneDynamic);
    memset(w, 0, sizeof *w);
}

void physics_reset(PhysicsWorld *w) {
    const PmxModel *m = w->model;
    for (int i = 0; i < w->bodyCount; ++i) {
        PhysicsBody *b = &w->bodies[i];
        /* body.position means BONE HEAD (bake output); before the first bake the rest pose must
         * already be the head, otherwise apply_physics stretches meshes (bangs looked too long) */
        b->position = (b->boneIndex >= 0 && b->boneIndex < m->boneCount) ? m->bones[b->boneIndex].position : b->restPosition;
        b->orientation = b->restOrientation;
        b->linearVelocity = v3_zero(); b->angularVelocity = v3_zero(); b->smoothInit = 0;
        w->targetPos[i] = b->position; w->targetOri[i] = b->restOrientation;
    }
    for (int p = 0; p < w->nPart; ++p) {
        int bone = w->pBone[p]; Vec3 r;
        if (w->pIsTail[p]) r = v3(m->bones[bone].position.x + w->tailLoc[bone][0], m->bones[bone].position.y + w->tailLoc[bone][1], m->bones[bone].position.z + w->tailLoc[bone][2]);
        else r = m->bones[bone].position;
        w->px[p][0] = w->pxp[p][0] = w->pa[p][0] = r.x;
        w->px[p][1] = w->pxp[p][1] = w->pa[p][1] = r.y;
        w->px[p][2] = w->pxp[p][2] = w->pa[p][2] = r.z;
        if (w->paOld) { w->paOld[p][0] = r.x; w->paOld[p][1] = r.y; w->paOld[p][2] = r.z; }
    }
    /* prime the pose with the rest pose so the first solve does not see a huge pose jump */
    for (int i = 0; i < w->model->boneCount; ++i) {
        if (w->animRot) { w->animRot[i] = q_ident(); w->poseRot[i] = q_ident(); }
        if (w->animPos) {
            w->animPos[i][0] = w->posePos[i][0] = m->bones[i].position.x;
            w->animPos[i][1] = w->posePos[i][1] = m->bones[i].position.y;
            w->animPos[i][2] = w->posePos[i][2] = m->bones[i].position.z;
        }
    }
    for (int i = 0; i < w->bodyCount; ++i) {
        PhysicsBody *b = &w->bodies[i];
        if (b->boneIndex >= 0 && b->boneIndex < w->model->boneCount) b->orientation = b->restOrientation;
    }
    rebuild_colliders(w);
    rest_lengths(w);

    /* ---- seam pairs: cloth pieces that touch at rest must stay attached ----
     * Neighbouring garment panels live in different particle chains, so a hard body/skirt
     * projection can push them apart and the outfit splits open at the seam. Find
     * cross-chain particle pairs that were coincident at rest and constrain their distance. */
    {
        int cap = 4096, n = 0;
        int32_t *pa = (int32_t *)mc_xmalloc((size_t)cap * sizeof(int32_t));
        int32_t *pb = (int32_t *)mc_xmalloc((size_t)cap * sizeof(int32_t));
        float *pl = (float *)mc_xmalloc((size_t)cap * sizeof(float));
        int *chain = (int *)mc_xmalloc((size_t)(w->nPart ? w->nPart : 1) * sizeof(int));
        for (int i = 0; i < w->nPart; ++i) { int c = i; while (w->pPar[c] >= 0) c = w->pPar[c]; chain[i] = c; }
        float (*prest)[3] = (float (*)[3])mc_xmalloc((size_t)cap * sizeof(float) * 3);
        for (int i = 0; i < w->nPart; ++i) {
            if (w->pIsTail[i]) continue;
            int bi = w->bodyOfPart[i];
            if (w->bodies[bi].shape != 1 || w->pHair[i]) continue; /* garment boxes only */
            Vec3 ri = m->bones[w->pBone[i]].position;
            for (int j = i + 1; j < w->nPart; ++j) {
                if (w->pIsTail[j] || chain[i] == chain[j]) continue;
                int bj = w->bodyOfPart[j];
                if (w->bodies[bj].shape != 1 || w->pHair[j]) continue;
                Vec3 rj = m->bones[w->pBone[j]].position;
                float dx = ri.x - rj.x, dy = ri.y - rj.y, dz = ri.z - rj.z;
                float d = sqrtf(dx * dx + dy * dy + dz * dz);
                /* a real seam: the panels' boxes overlap at rest (shared hem / waist line) */
                float reach = 0.7f * (w->bodies[bi].collisionBound + w->bodies[bj].collisionBound);
                if (d > reach) continue;
                {
                    /* keep only the nearest partner per particle to avoid a fully rigid blob */
                    int haveA = 0, haveB = 0;
                    for (int q = 0; q < n; ++q) { if (pa[q] == i || pb[q] == i) haveA++; if (pa[q] == j || pb[q] == j) haveB++; }
                    if (haveA >= 2 || haveB >= 2) continue;
                }
                if (n == cap) { cap *= 2; pa = (int32_t *)mc_xrealloc(pa, (size_t)cap * sizeof(int32_t)); pb = (int32_t *)mc_xrealloc(pb, (size_t)cap * sizeof(int32_t)); pl = (float *)mc_xrealloc(pl, (size_t)cap * sizeof(float)); prest = (float (*)[3])mc_xrealloc(prest, (size_t)cap * sizeof(float) * 3); }
                pa[n] = i; pb[n] = j; pl[n] = d;
                prest[n][0] = rj.x - ri.x; prest[n][1] = rj.y - ri.y; prest[n][2] = rj.z - ri.z;
                n++;
            }
        }
        free(chain);
        w->nPair = n; w->pairA = pa; w->pairB = pb; w->pairLen = pl; w->pairRest = prest;
        fprintf(stderr, "[physics] seam pairs joining garment pieces: %d\n", n);
    }
    w->steps = 0; w->nonFiniteRecoveries = 0; w->poseReady = 0;
}

void physics_set_collision_softness(PhysicsWorld *w, float s) { w->collisionSoftness = mc_clampf(s, 0.05f, 1.0f); }
void physics_set_mode2_collision(PhysicsWorld *w, int mask, float minDepth, float angleScale) { w->mode2CollisionMask = mask & 15; w->mode2MinDepth = mc_clampf(minDepth, 0, 0.8f); w->mode2AngleScale = mc_clampf(angleScale, 0.05f, 3.0f); }
void physics_set_hair_collision(PhysicsWorld *w, float pad, float angleScale) { w->hairCollisionPad = mc_clampf(pad, 0.15f, 3.5f); w->mode2HairAngleScale = mc_clampf(angleScale, 0.05f, 3.0f); }

void physics_sync_kinematics(PhysicsWorld *w, const Quat *boneRot, const Vec3 *bonePos, const Vec3 *boneRest, int boneCount) {
    int nbm = w->model->boneCount;
    if (boneCount > nbm) boneCount = nbm;
    /* mode0 colliders follow FK */
    for (int i = 0; i < w->bodyCount; ++i) {
        PhysicsBody *b = &w->bodies[i];
        if (!pb_kinematic(b)) continue;
        int bi = b->boneIndex;
        if (bi < 0 || bi >= boneCount) continue;
        Vec3 local = v3_sub(b->restPosition, boneRest[bi]);
        b->position = v3_add(bonePos[bi], q_rot(boneRot[bi], local));
        b->orientation = q_normalize(q_mul(boneRot[bi], b->restOrientation));
    }
    /* FK snapshot used by pull targets and the rotation fit. The working pose (posePos/poseRot)
     * is the LAST BAKED (particle-driven) pose: dynamic bones keep it so contact geometry during
     * the solve matches what was rendered last frame; only non-dynamic bones are overwritten by
     * the animation here. On the first sync after a reset everything starts from the animation. */
    for (int i = 0; i < boneCount; ++i) {
        w->animPos[i][0] = bonePos[i].x; w->animPos[i][1] = bonePos[i].y; w->animPos[i][2] = bonePos[i].z;
        w->animRot[i] = boneRot[i];
        if (!w->poseReady || w->bodyOfBone[i] < 0) {
            w->posePos[i][0] = bonePos[i].x; w->posePos[i][1] = bonePos[i].y; w->posePos[i][2] = bonePos[i].z;
            w->poseRot[i] = boneRot[i];
        }
    }
    w->poseReady = 1;
    for (int i = boneCount; i < nbm; ++i) { w->animRot[i] = q_ident(); w->poseRot[i] = q_ident(); w->animPos[i][0] = w->animPos[i][1] = w->animPos[i][2] = 0; w->posePos[i][0] = w->posePos[i][1] = w->posePos[i][2] = 0; }
    /* Low-pass the orientation of spring-driven hair so dense VMD jitter cannot shake it
     * (both the pull target metric and the rotation fit read this snapshot). */
    for (int i = 0; i < w->bodyCount; ++i) {
        PhysicsBody *b = &w->bodies[i];
        if (!(b->hairFixed || b->springK > 0)) continue;
        int bi = b->boneIndex;
        if (bi < 0 || bi >= boneCount) continue;
        if (!b->smoothInit) { b->smoothOri = w->animRot[bi]; b->smoothInit = 1; }
        else b->smoothOri = q_normalize(q_slerp(b->smoothOri, w->animRot[bi], 0.08f));
        w->animRot[bi] = b->smoothOri;
        w->poseRot[bi] = b->smoothOri;
    }
    /* animation targets per particle + legacy target metrics */
    for (int p = 0; p < w->nPart; ++p) {
        int bone = w->pBone[p];
        if (w->paOld) { w->paOld[p][0] = w->pa[p][0]; w->paOld[p][1] = w->pa[p][1]; w->paOld[p][2] = w->pa[p][2]; }
        if (w->pIsTail[p]) {
            Vec3 off = q_rot(w->animRot[bone], v3(w->tailLoc[bone][0], w->tailLoc[bone][1], w->tailLoc[bone][2]));
            w->pa[p][0] = w->animPos[bone][0] + off.x;
            w->pa[p][1] = w->animPos[bone][1] + off.y;
            w->pa[p][2] = w->animPos[bone][2] + off.z;
        } else {
            w->pa[p][0] = w->animPos[bone][0]; w->pa[p][1] = w->animPos[bone][1]; w->pa[p][2] = w->animPos[bone][2];
        }
    }
    for (int i = 0; i < w->bodyCount; ++i) {
        PhysicsBody *b = &w->bodies[i];
        int bi = b->boneIndex;
        if (bi < 0 || bi >= boneCount) continue;
        Vec3 local = v3_sub(b->restPosition, boneRest[bi]);
        w->targetPos[i] = v3_add(bonePos[bi], q_rot(boneRot[bi], local));
        w->targetOri[i] = q_normalize(q_mul(w->animRot[bi], b->restOrientation));
    }
    rebuild_colliders(w);
}

/* Robin-style contact push: project the particle to the contact surface; when the previous
 * position was already on the collider side (moving through), slide to the surface instead of
 * bouncing along the normal - this is what prevents contact oscillation. */
static void contact_push(PhysicsWorld *w, float *x, const float *prev, Vec3 cp, Vec3 pt, Vec3 n, float dist, float eff, float *acc, uint8_t *hit) {
    (void)w; (void)x;
    Vec3 push;
    Vec3 dp = v3(prev[0] - cp.x, prev[1] - cp.y, prev[2] - cp.z);
    int slide = getenv("MMDCPP_NOSLIDE") == NULL;
    if (slide && v3_dot(dp, n) < 0.0f) {
        /* previous position was on the collider side: slide the CONTACT POINT to the surface */
        float kk = eff / fmaxf(vlen(dp), 1e-9f);
        Vec3 target = v3_add(cp, v3_mul(dp, kk));
        push = v3_sub(target, pt);
    } else {
        /* n is a UNIT normal here (Robin's particle_block multiplies f by the unnormalised
         * offset vector d): push = n * (eff - dist). The previous n*(eff-dist)/dist overshot
         * by 1/dist - a particle near the capsule axis was punched metres away per iteration,
         * which is exactly the cloth/skirt explosion seen in the self-test. */
        push = v3_mul(n, eff - dist);
    }
    /* full projection, exactly like Robin's particle_block (no softness) */
    acc[0] += push.x; acc[1] += push.y; acc[2] += push.z; *hit = 1;
}

/* Radius of the cloth/hair PARTICLE (not of the whole MMD rigid box) - upstream Robin collides
 * spring particles of radius ~0.004..0.012 m against body capsules; in this viewer's PMX units
 * that is ~0.05..0.14. Using the full authored box/capsule (0.3..0.9 units wide) as a hard
 * position-projected collider threw cloth metres away from the legs every solver iteration. */
static float particle_contact_radius(const PhysicsWorld *w, const PhysicsBody *b, int p) {
    int g = w->pGroup ? w->pGroup[p] : PG_CLOTH;
    float r;
    switch (g) {
    case PG_HAIR:   r = 0.14f * w->hairCollisionPad; break;
    case PG_SKIRT:  r = 0.12f; break;
    case PG_RIBBON: r = 0.11f; break;
    case PG_SLEEVE: r = 0.09f; break;
    case PG_WING:   r = 0.09f; break;
    case PG_BOWTIE: r = 0.07f; break;
    case PG_EARRING:r = 0.05f; break;
    default:        r = fmaxf(0.06f, b->collisionRadius); break;
    }
    if (g != PG_HAIR && g != PG_BANGS) {
        const char *e = getenv("MMDCPP_CLOTHRAD");
        if (e) { float v = (float)atof(e); if (v >= 0.2f && v <= 5.0f) r *= v; }
    }
    return r;
}

static void collide(PhysicsWorld *w, const Vec3 *cOffA, const Vec3 *axisA, float *acc, uint8_t *phit) {
    if (!w->collisionEnabled) return;
    int np = w->nPart;
    for (int p = 0; p < np; ++p) {
        int bi = w->bodyOfPart[p];
        PhysicsBody *b = &w->bodies[bi];
        if (b->hairFixed) continue; /* front braids stay pinned to the animation */
        if (w->pIsTail[p]) continue; /* tail particles only steer the bake; the head owns contact */
        float *x = w->px[p], *prev = w->pxp[p];
        float pr = particle_contact_radius(w, b, p);
        Vec3 ctr = v3(x[0], x[1], x[2]);
        (void)cOffA; (void)axisA;
        /* Robin particle_block: each spring particle is a thin sphere against kinematic body
         * capsules. (Tried fatter hair capsules / extra surface probes and box sampling here:
         * all of them re-introduced visible shivering and did not lower the penetration metric;
         * upstream's own strands are many thin particles, which is what this chain approximates.) */
        for (int ci = 0; ci < w->colliderCount; ++ci) {
            const Collider *col = &w->colliders[ci];
            const PhysicsBody *k = &w->bodies[col->bodyIndex];
            if (b == k || !physics_mask_collides(b, k)) continue;
            Vec3 k0 = v3_sub(col->center, col->axisHalf), k1 = v3_add(col->center, col->axisHalf);
            Vec3 seg = v3_sub(k1, k0);
            float l2 = v3_dot(seg, seg);
            float t = l2 > 1e-12f ? mc_clampf(v3_dot(v3_sub(ctr, k0), seg) / l2, 0.0f, 1.0f) : 0.0f;
            Vec3 cpK = v3_add(k0, v3_mul(seg, t));
            Vec3 d = v3_sub(ctr, cpK);
            float dl = vlen(d);
            float eff = pr + col->radius;
            if (dl >= eff) continue;
            Vec3 n = dl > 1e-5f ? v3_mul(d, 1.0f / dl) : v3(0, 1, 0);
            contact_push(w, x, prev, cpK, ctr, n, dl, eff, acc + 3 * p, &phit[p]);
        }
        /* floor (thin particles can approach the ground; keep a small clearance) */
        if (w->pPar[p] >= 0 && x[1] < pr) {
            acc[3 * p + 1] += (pr - x[1]);
            phit[p] = 1;
        }
    }
    for (int p = 0; p < np; ++p) {
        if (phit[p]) {
            int bi = w->bodyOfPart[p];
            w->collisionShift[bi].x += acc[3 * p];
            w->collisionShift[bi].y += acc[3 * p + 1];
            w->collisionShift[bi].z += acc[3 * p + 2];
            w->px[p][0] += acc[3 * p]; w->px[p][1] += acc[3 * p + 1]; w->px[p][2] += acc[3 * p + 2];
            acc[3 * p] = acc[3 * p + 1] = acc[3 * p + 2] = 0.0f; phit[p] = 0;
        }
    }
}

/* Back-hair vs garment clearance. Long back hair (Hair11/12/13) must not touch the garment
 * surfaces behind the body: keep 3 cm (0.36 PMX units; 1 cm ~= 0.12 units on this model;
 * MMDCPP_HAIRGAP overrides in PMX units, negative disables).
 * Unlike the disabled old gap pass (2.4x fat padding against every cloth box, animation-pose
 * boxes, summed hard projections), this one is small and targeted:
 *   - only the six long back-hair bodies (Hair11/12/13 L/R) - not front braids, not side locks;
 *   - only real garments (skirt Q/qd, sleeves 左x/右x, shoulder drapes pj/pf, waist bow) ;
 *     head ornaments (F_/F2_ ribbons, qf locks) are skipped so the hair is not shoved off its
 *     own hairpieces;
 *   - the requirement is surface-to-surface: hair capsule radius + box proxy radius + gap,
 *     measured from the hair capsule axis to the box using the same box_seg_contact_p the
 *     self-test uses, on the baked (rendered) pose so solving and measurement agree;
 *   - each push is capped per iteration and runs inside the normal constraint loop, so the
 *     rest-length + cone leash immediately redistribute it along the strand.
 * The push is applied to the hair particle directly (and logged in collisionShift so the
 * contact-frame velocity damping treats it like any other contact). */
static void hair_cloth_clearance(PhysicsWorld *w, const Vec3 *cOffA, const Vec3 *axisA) {
    if (!w->collisionEnabled || w->hairClothGap < -0.5f) return;
    int nb = w->bodyCount;
    if (w->nPart <= 0) return;
    /* Gentle per-box per-iteration push: at 3 cm the 0.35 cap made the strands flutter
     * (>150 mrad 37 events, flutter8 9); 0.12 keeps >400 mrad at 0 with similar clearance. */
    float cap = 0.12f;
    { const char *e = getenv("MMDCPP_GAPCAP"); if (e) { float v = (float)atof(e); if (v >= 0.02f && v <= 2.0f) cap = v; } }
    for (int p = 0; p < w->nPart; ++p) {
        if (w->pIsTail[p]) continue;                   /* direction endpoint only; the capsule covers the tip */
        int bi = w->bodyOfPart[p];
        PhysicsBody *b = &w->bodies[bi];
        if (!w->pGroup || w->pGroup[p] != PG_HAIR || b->shape != 2 || b->hairFixed) continue;
        int bone = b->boneIndex; if (bone < 0 || bone >= w->model->boneCount) continue;
        const char *hn = w->model->bones[bone].name;
        if (!hn || !strstr(hn, "Hair")) continue;      /* excludes qf_ side locks classified as PG_HAIR */
        float rH = b->collisionRadius;
        Vec3 ctr = v3(w->px[p][0] + cOffA[bi].x, w->px[p][1] + cOffA[bi].y, w->px[p][2] + cOffA[bi].z);
        Vec3 s0 = v3_sub(ctr, axisA[bi]), s1 = v3_add(ctr, axisA[bi]);
        Vec3 tot = v3_zero(); int hits = 0;
        for (int ki = 0; ki < nb; ++ki) {
            PhysicsBody *cb = &w->bodies[ki];
            if (cb->physicsMode == 0 || cb->shape != 1 || ki == bi) continue;
            int cb_bone = cb->boneIndex; if (cb_bone < 0 || cb_bone >= w->model->boneCount) continue;
            const char *cn = w->model->bones[cb_bone].name; if (!cn) continue;
            if (strstr(cn, "Hair")) continue;
            if (strstr(cn, "F_") || strstr(cn, "F2_") || strstr(cn, "qf_")) continue; /* hair ornaments */
            if (w->hPart[ki] < 0) continue;
            Vec3 cctr; Quat cori;
            if (w->poseReady) {
                Quat rot = w->poseRot[cb_bone];
                Vec3 off = q_rot(rot, w->boneToCenterRest[ki]);
                cctr = v3(w->posePos[cb_bone][0] + off.x, w->posePos[cb_bone][1] + off.y, w->posePos[cb_bone][2] + off.z);
                cori = q_mul(rot, cb->restOrientation);
            } else {
                Quat rot = w->animRot[cb_bone];
                Vec3 off = q_rot(rot, w->boneToCenterRest[ki]);
                cctr = v3(w->animPos[cb_bone][0] + off.x, w->animPos[cb_bone][1] + off.y, w->animPos[cb_bone][2] + off.z);
                cori = q_mul(rot, cb->restOrientation);
            }
            float reach = vlen(axisA[bi]) + rH + w->hairClothGap + cb->collisionBound + cb->collisionRadius + 0.05f;
            Vec3 dd = v3_sub(cctr, ctr);
            if (v3_dot(dd, dd) > reach * reach) continue;
            Vec3 nBox, boxPt, segPt;
            float dist = box_seg_contact_p(cctr, cori, cb->size, s0, s1, &nBox, &boxPt, &segPt);
            float need = rH + cb->collisionRadius + w->hairClothGap;
            if (dist >= need) continue;
            float pen = need - dist;
            if (pen > cap) pen = cap;                   /* per-box per-iteration cap */
            tot = v3_add(tot, v3_mul(nBox, -pen));      /* hair moves opposite to the box's escape normal */
            hits++;
        }
        if (hits) {
            w->px[p][0] += tot.x; w->px[p][1] += tot.y; w->px[p][2] += tot.z;
            w->collisionShift[bi] = v3_add(w->collisionShift[bi], tot);
        }
    }
}

/* Disabled experiments: (1) a soft 14-point cloth-surface give sampled on the baked box pose and
 * (2) the old hard hair/ribbon-vs-cloth box gap passes (2.4x padding, animation-pose boxes).
 * Both were measured against the self-test: the surface vote kept nudging already-converged cloth
 * (settle speed 0.04 -> 14.4) without lowering the proxy penetration, and those fat box-gap
 * passes fought the cone leash and made strands shiver. They are kept here only for reference;
 * the active path is collide() + hair_cloth_clearance() + bake_pose(). */
#if 0
/* Robin collide_surface, adapted to PMX boxes: each dynamic cloth rigid body (skirt panel,
 * sleeve, ribbon, wing) is sampled at its 14 corner/face-centre surface points in the last
 * baked pose. Sample points that fall inside a kinematic body capsule vote for a separation
 * displacement; the averaged vote moves the owning spring particle, capped to a small step per
 * call (upstream surface.max_step = 0.003 m). This is a soft, lever-averaged cloth give - the
 * opposite of the old hard whole-box projection that punched cloth metres away. The base
 * particle collision above still handles the bones themselves. */
static void collide_surface(PhysicsWorld *w) {
    if (!w->collisionEnabled) return;
    static const float OFF[14][3] = { {1,1,1},{1,1,-1},{1,-1,1},{1,-1,-1},{-1,1,1},{-1,1,-1},{-1,-1,1},{-1,-1,-1},{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1} };
    float maxStep = 0.02f;
    { const char *e = getenv("MMDCPP_SURFMAX"); if (e) { float v = (float)atof(e); if (v >= 0.0f && v <= 0.5f) maxStep = v; } }
    if (maxStep <= 0.0f) return;
    for (int p = 0; p < w->nPart; ++p) {
        if (w->pIsTail[p]) continue;
        int bi = w->bodyOfPart[p]; PhysicsBody *b = &w->bodies[bi];
        uint8_t g = w->pGroup ? w->pGroup[p] : PG_CLOTH;
        if (g == PG_HAIR || g == PG_BANGS || g == PG_EARRING) continue; /* hair handled above; braids are fixed */
        if (b->shape != 1 || b->hairFixed) continue;                     /* cloth boxes only */
        int bone = b->boneIndex; if (bone < 0 || bone >= w->model->boneCount) continue;
        /* must sample the RENDERED box: bone head = posePos (parent-propagated baked position,
         * not necessarily px[p]) + rest local offset rotated by poseRot; caller runs bake_pose
         * just before this so the sample pose is the current particle fit. */
        Quat rot = w->poseRot[bone];
        Vec3 off = q_rot(rot, w->boneToCenterRest[bi]);
        Vec3 ctr = v3(w->posePos[bone][0] + off.x, w->posePos[bone][1] + off.y, w->posePos[bone][2] + off.z);
        Quat ori = q_mul(rot, b->restOrientation);
        float bound = b->collisionBound + 0.02f;
        Vec3 tot = v3_zero(); int hits = 0;
        for (int ci = 0; ci < w->colliderCount; ++ci) {
            const Collider *col = &w->colliders[ci];
            const PhysicsBody *k = &w->bodies[col->bodyIndex];
            if (b == k || !physics_mask_collides(b, k)) continue;
            float kreach = vlen(col->axisHalf) + col->radius + bound;
            Vec3 dc = v3_sub(ctr, col->center);
            if (v3_dot(dc, dc) > kreach * kreach) continue;
            Vec3 k0 = v3_sub(col->center, col->axisHalf), k1 = v3_add(col->center, col->axisHalf);
            Vec3 seg = v3_sub(k1, k0);
            float l2 = v3_dot(seg, seg);
            float margin = col->radius + 0.03f;
            for (int si = 0; si < 14; ++si) {
                Vec3 local = v3(OFF[si][0] * 0.9f * b->size.x, OFF[si][1] * 0.9f * b->size.y, OFF[si][2] * 0.9f * b->size.z);
                Vec3 sp = v3_add(ctr, q_rot(ori, local));
                float t = l2 > 1e-12f ? mc_clampf(v3_dot(v3_sub(sp, k0), seg) / l2, 0.0f, 1.0f) : 0.0f;
                Vec3 cpK = v3_add(k0, v3_mul(seg, t));
                Vec3 d = v3_sub(sp, cpK);
                float dl = vlen(d);
                if (dl >= margin) continue;
                Vec3 n = dl > 1e-5f ? v3_mul(d, 1.0f / dl) : v3(0, 1, 0);
                tot = v3_add(tot, v3_mul(n, margin - dl));
                hits++;
            }
        }
        if (!hits) continue;
        Vec3 mv = v3_mul(tot, 1.0f / (float)hits);
        float ml = vlen(mv);
        if (ml > maxStep) mv = v3_mul(mv, maxStep / ml);
        w->px[p][0] += mv.x; w->px[p][1] += mv.y; w->px[p][2] += mv.z;
    }
}

/* Hard hair-vs-garment gap: run after the main solve in dedicated passes (each pass re-reads the
 * garment's current particle pose), so the strand can never stay inside the padded shell.
 * Trailing ribbons (F_ chains) live in the space BETWEEN the hair and the garment, so they are
 * held off the garment on the inside and the hair is held off them on the outside. */
static void hair_cloth_gap(PhysicsWorld *w, const Vec3 *cOffA, const Vec3 *axisA, float *acc, uint8_t *phit) {
    if (!w->collisionEnabled) return;
    int np = w->nPart;
    for (int p = 0; p < np; ++p) {
        int bi = w->bodyOfPart[p];
        PhysicsBody *b = &w->bodies[bi];
        if (b->hairFixed || w->pIsTail[p] || body_kind_bit(w, b) != 1 || b->shape != 2) continue;
        float pr = b->collisionRadius * w->hairCollisionPad;
        float *x = w->px[p];
        Vec3 ctr = v3(x[0] + cOffA[bi].x, x[1] + cOffA[bi].y, x[2] + cOffA[bi].z);
        Vec3 s0 = v3_sub(ctr, axisA[bi]), s1 = v3_add(ctr, axisA[bi]);
        float reach = vlen(axisA[bi]) + pr;
        for (int ki = 0; ki < w->bodyCount; ++ki) {
            PhysicsBody *cb = &w->bodies[ki];
            if (cb->physicsMode == 0 || cb->shape != 1 || ki == bi) continue;
            if (!physics_mask_collides(b, cb)) continue; /* respect PMX collision groups */
            if (cb->boneIndex >= 0 && cb->boneIndex < w->model->boneCount && strstr(w->model->bones[cb->boneIndex].name, "Hair")) continue;
            int cp_i = w->hPart[ki];
            if (cp_i < 0) continue;
            Vec3 cctr = v3(w->px[cp_i][0] + cOffA[ki].x, w->px[cp_i][1] + cOffA[ki].y, w->px[cp_i][2] + cOffA[ki].z);
            Vec3 dc = v3_sub(cctr, ctr);
            float rr = reach + cb->collisionBound;
            if (v3_dot(dc, dc) > rr * rr) continue;
            Quat cori = q_mul(w->poseRot[cb->boneIndex >= 0 ? cb->boneIndex : 0], cb->restOrientation);
            Vec3 nBox, boxPt, segPt;
            float dist = box_seg_contact_p(cctr, cori, cb->size, s0, s1, &nBox, &boxPt, &segPt);
            float pen = pr - dist;
            if (pen > 0.001f) {
                Vec3 push = v3_mul(nBox, -fminf(pen, 0.5f));
                acc[3 * p] += push.x; acc[3 * p + 1] += push.y; acc[3 * p + 2] += push.z; phit[p] = 1;
            }
        }
    }
    for (int p = 0; p < np; ++p) {
        if (phit[p]) {
            int bi = w->bodyOfPart[p];
            w->collisionShift[bi].x += acc[3 * p]; w->collisionShift[bi].y += acc[3 * p + 1]; w->collisionShift[bi].z += acc[3 * p + 2];
            w->px[p][0] += acc[3 * p]; w->px[p][1] += acc[3 * p + 1]; w->px[p][2] += acc[3 * p + 2];
            acc[3 * p] = acc[3 * p + 1] = acc[3 * p + 2] = 0.0f; phit[p] = 0;
        }
    }
}

/* Trailing ribbon chains (F_) must float BETWEEN the hair (outside) and the garment (inside):
 * hold them off the garment boxes like the hair, but with the plain radius (no hair pad). */
static void ribbon_cloth_gap(PhysicsWorld *w, const Vec3 *cOffA, const Vec3 *axisA, float *acc, uint8_t *phit) {
    if (!w->collisionEnabled) return;
    int np = w->nPart;
    for (int p = 0; p < np; ++p) {
        int bi = w->bodyOfPart[p];
        PhysicsBody *b = &w->bodies[bi];
        if (w->pIsTail[p] || b->shape != 1) continue;
        if (b->boneIndex < 0 || b->boneIndex >= w->model->boneCount) continue;
        if (!strstr(w->model->bones[b->boneIndex].name, "F_")) continue;
        float pr = b->collisionRadius;
        float *x = w->px[p];
        Vec3 ctr = v3(x[0] + cOffA[bi].x, x[1] + cOffA[bi].y, x[2] + cOffA[bi].z);
        for (int ki = 0; ki < w->bodyCount; ++ki) {
            PhysicsBody *cb = &w->bodies[ki];
            if (cb->physicsMode == 0 || cb->shape != 1 || ki == bi) continue;
            if (!physics_mask_collides(b, cb)) continue;
            if (cb->boneIndex >= 0 && cb->boneIndex < w->model->boneCount && strstr(w->model->bones[cb->boneIndex].name, "Hair")) continue;
            int cp_i = w->hPart[ki];
            if (cp_i < 0) continue;
            Vec3 cctr = v3(w->px[cp_i][0] + cOffA[ki].x, w->px[cp_i][1] + cOffA[ki].y, w->px[cp_i][2] + cOffA[ki].z);
            Vec3 dc = v3_sub(cctr, ctr);
            float rr = pr + cb->collisionBound;
            if (v3_dot(dc, dc) > rr * rr) continue;
            Quat cori = q_mul(w->poseRot[cb->boneIndex >= 0 ? cb->boneIndex : 0], cb->restOrientation);
            Vec3 nBox, boxPt, segPt;
            float dist = box_seg_contact_p(cctr, cori, cb->size, ctr, ctr, &nBox, &boxPt, &segPt);
            float pen = pr - dist;
            if (pen > 0.001f) {
                Vec3 push = v3_mul(nBox, -fminf(pen, 0.5f));
                acc[3 * p] += push.x; acc[3 * p + 1] += push.y; acc[3 * p + 2] += push.z; phit[p] = 1;
            }
        }
    }
    for (int p = 0; p < np; ++p) {
        if (phit[p]) {
            int bi = w->bodyOfPart[p];
            w->collisionShift[bi].x += acc[3 * p]; w->collisionShift[bi].y += acc[3 * p + 1]; w->collisionShift[bi].z += acc[3 * p + 2];
            w->px[p][0] += acc[3 * p]; w->px[p][1] += acc[3 * p + 1]; w->px[p][2] += acc[3 * p + 2];
            acc[3 * p] = acc[3 * p + 1] = acc[3 * p + 2] = 0.0f; phit[p] = 0;
        }
    }
}

#endif /* disabled surface / box-gap experiments */

/* Propagate a fitted pose through static children (dynamic children bake themselves later). */
static void prop_pose(PhysicsWorld *w, int bone) {
    const PmxModel *m = w->model;
    for (int c = 0; c < m->boneCount; ++c) {
        if (m->bones[c].parent != bone) continue;
        if (w->bodyOfBone[c] >= 0) continue;
        Quat ip = q_conj(w->animRot[bone]);
        Quat lrot = q_mul(ip, w->animRot[c]);
        Vec3 lpos = q_rot(ip, v3_sub(v3(w->animPos[c][0], w->animPos[c][1], w->animPos[c][2]),
                                     v3(w->animPos[bone][0], w->animPos[bone][1], w->animPos[bone][2])));
        w->poseRot[c] = q_mul(w->poseRot[bone], lrot);
        Vec3 np_ = v3_add(v3(w->posePos[bone][0], w->posePos[bone][1], w->posePos[bone][2]), q_rot(w->poseRot[bone], lpos));
        w->posePos[c][0] = np_.x; w->posePos[c][1] = np_.y; w->posePos[c][2] = np_.z;
        prop_pose(w, c);
    }
}

/* Fit each dynamic bone's rotation from animated direction -> particle direction (Robin msp_bake). */
static void bake_pose(PhysicsWorld *w) {
    const PmxModel *m = w->model;
    int nbm = m->boneCount;
    for (int bone = 0; bone < nbm; ++bone) {
        int b = w->bodyOfBone[bone];
        if (b < 0) continue;
        PhysicsBody *bd = &w->bodies[b];
        int par = m->bones[bone].parent;
        Quat rot_pb0;
        float pos_pb0[3];
        if (par >= 0 && par < nbm) {
            Quat ip = q_conj(w->animRot[par]);
            Quat lrot = q_mul(ip, w->animRot[bone]);
            Vec3 lpos = q_rot(ip, v3_sub(v3(w->animPos[bone][0], w->animPos[bone][1], w->animPos[bone][2]),
                                         v3(w->animPos[par][0], w->animPos[par][1], w->animPos[par][2])));
            rot_pb0 = q_mul(w->poseRot[par], lrot);
            Vec3 pp = v3_add(v3(w->posePos[par][0], w->posePos[par][1], w->posePos[par][2]), q_rot(w->poseRot[par], lpos));
            pos_pb0[0] = pp.x; pos_pb0[1] = pp.y; pos_pb0[2] = pp.z;
        } else {
            rot_pb0 = w->animRot[bone];
            pos_pb0[0] = w->animPos[bone][0]; pos_pb0[1] = w->animPos[bone][1]; pos_pb0[2] = w->animPos[bone][2];
        }
        int h = w->hPart[b];
        if (h < 0) continue;
        Vec3 d0 = v3_zero(), d1 = v3_zero();
        int nk = 0;
        for (int k = w->kidsOff[b]; k < w->kidsOff[b + 1]; ++k) {
            int c = w->kids[k];
            int hc = w->hPart[c];
            if (hc < 0) continue;
            Vec3 delta = v3_sub(m->bones[w->bodies[c].boneIndex].position, m->bones[bone].position);
            d0 = v3_add(d0, q_rot(rot_pb0, delta));
            d1 = v3_add(d1, v3_sub(v3(w->px[hc][0], w->px[hc][1], w->px[hc][2]), v3(pos_pb0[0], pos_pb0[1], pos_pb0[2])));
            nk++;
        }
        if (nk == 0) {
            int t = w->tPart[b];
            d0 = q_rot(rot_pb0, v3(w->tailLoc[bone][0], w->tailLoc[bone][1], w->tailLoc[bone][2]));
            if (t >= 0) d1 = v3_sub(v3(w->px[t][0], w->px[t][1], w->px[t][2]), v3(pos_pb0[0], pos_pb0[1], pos_pb0[2]));
            else d1 = d0;
        } else {
            d0 = v3_mul(d0, 1.0f / (float)nk);
            d1 = v3_mul(d1, 1.0f / (float)nk);
        }
        Quat R = rot_between(d0, d1);
        /* Near-180 degree d0/d1 makes the rotation axis ill-conditioned (tiny changes flip the
         * axis -> visible twitch). Clamp the fitted correction per frame: still allows fast swings
         * (0.15 rad * 60 = 515 deg/s) but removes the instability. Swept 0.785/0.5/0.35/0.25/0.15:
         * back-hair flutter 35 -> 1 and >150mrad events 76 -> 0 with monotonically better numbers. */
        {
            float wq = fabsf(R.w); if (wq > 1.0f) wq = 1.0f;
            float ang = 2.0f * acosf(wq);
            const float angMax = 0.15f;
            if (ang > angMax) R = q_slerp(q_ident(), R, angMax / ang);
        }
        Quat newrot = q_normalize(q_mul(R, rot_pb0));
        w->poseRot[bone] = newrot;
        w->posePos[bone][0] = pos_pb0[0]; w->posePos[bone][1] = pos_pb0[1]; w->posePos[bone][2] = pos_pb0[2];
        bd->position = v3(pos_pb0[0], pos_pb0[1], pos_pb0[2]);
        bd->orientation = q_normalize(q_mul(newrot, bd->restOrientation));
        prop_pose(w, bone);
    }
}

void physics_step(PhysicsWorld *w, float dt) {
    if (!(dt > 0) || w->bodyCount == 0 || w->nPart <= 0) return;
    if (dt > 0.1f) dt = 0.1f;
    int substeps = dt > 0.0125f ? (dt > 0.03f ? 4 : 2) : 1; /* upstream springs.PARAMS substeps=2 */
    { const char *su = getenv("MMDCPP_SUB"); if (su) { int v = atoi(su); if (v >= 1 && v <= 8) substeps = v; } }
    float h = dt / (float)substeps;
    int nb = w->bodyCount, np = w->nPart, nbm = w->model->boneCount;
    Vec3 *cOffA = (Vec3 *)mc_xmalloc((size_t)nb * sizeof(Vec3));
    Vec3 *axisA = (Vec3 *)mc_xmalloc((size_t)nb * sizeof(Vec3));
    for (int i = 0; i < nb; ++i) {
        PhysicsBody *b = &w->bodies[i];
        if (b->boneIndex >= 0 && b->boneIndex < nbm) {
            /* geometry follows the posed figure: dynamic parts use their last baked pose
             * (same orientation the selftest/renderer see), body colliders use FK. */
            Quat geomRot = w->poseRot[b->boneIndex];
            cOffA[i] = q_rot(geomRot, w->boneToCenterRest[i]);
            axisA[i] = q_rot(geomRot, w->capAxisRest[i]);
        } else { cOffA[i] = v3_zero(); axisA[i] = v3_zero(); }
    }
    float *acc = (float *)mc_xcalloc((size_t)np * 3 * sizeof(float));
    uint8_t *phit = (uint8_t *)mc_xcalloc((size_t)np);
    Quat *prevOri = (Quat *)mc_xmalloc((size_t)nb * sizeof(Quat));
    for (int i = 0; i < nb; ++i) prevOri[i] = w->bodies[i].orientation;

    float *vel = (float *)mc_xcalloc((size_t)np * 3 * sizeof(float));
    for (int s = 0; s < substeps; ++s) {
        /* Numeric damping floor (0.90 per substep): the plain Bullet-style PMX keep alone leaves
         * the gravity + cone-leash + rest-length loop in a large limit cycle (measured: strands
         * kept swinging ~100 deg/s after 5 s). With it, 300 settle steps end at v~0.04. */
        float kx = 0.90f;
        { const char *ke = getenv("MMDCPP_KEEPX"); if (ke) { float v = (float)atof(ke); if (v >= 0.5f && v <= 1.0f) kx = v; } }
        /* Verlet: v = x - xp (Robin msp_frame: velocity first, then bend damping, then integrate) */
        for (int p = 0; p < np * 3; ++p) vel[p] = w->px[p / 3][p % 3] - w->pxp[p / 3][p % 3];
        /* Robin bend damping: damp the velocity of a particle RELATIVE to its parent's motion
         * (plus the animated relative displacement), so strands keep their inertia as a whole
         * but stop high-frequency intra-chain flutter. */
        if (w->paOld) {
            for (int p = 0; p < np; ++p) {
                int pp = w->pPar[p];
                if (pp < 0 || w->pBend[p] <= 0.0f) continue;
                float keeprel = 1.0f - w->pBend[p];
                for (int k = 0; k < 3; ++k) {
                    float va = (w->pa[p][k] - w->paOld[p][k]) * (1.0f / (float)substeps);
                    float vap = (w->pa[pp][k] - w->paOld[pp][k]) * (1.0f / (float)substeps);
                    float vt = (vel[3 * pp + k] + va) - vap;
                    vel[3 * p + k] = vt + (vel[3 * p + k] - vt) * keeprel;
                }
            }
        }
        for (int p = 0; p < np; ++p) {
            float keep = powf(fmaxf(0.0f, 1.0f - w->pDamp[p]), h) * kx;
            float g = (w->pHasGrav[p] && w->pPar[p] >= 0) ? (w->gravityY * w->pGravK[p] * h * h) : 0.0f; /* pinned roots never sag */
            for (int k = 0; k < 3; ++k) {
                float v = vel[3 * p + k];
                w->pxp[p][k] = w->px[p][k];
                w->px[p][k] = w->px[p][k] + v * keep + (k == 1 ? g : 0.0f);
            }
        }
        if (getenv("MMDCPP_DBG2") && w->steps < 3 && np > 384)
            fprintf(stderr, "[dbg2] step=%d post_integrate px=(%.3f,%.3f,%.3f) pxp=(%.3f,%.3f,%.3f)\n",
                    w->steps, w->px[384][0], w->px[384][1], w->px[384][2], w->pxp[384][0], w->pxp[384][1], w->pxp[384][2]);
        memset(w->collisionShift, 0, (size_t)nb * sizeof(Vec3));
        /* pinned chain roots follow the animation exactly */
        for (int p = 0; p < np; ++p) {
            if (w->pPar[p] < 0) {
                for (int k = 0; k < 3; ++k) { w->px[p][k] = w->pa[p][k]; w->pxp[p][k] = w->pa[p][k]; }
            }
        }
        /* pull each particle toward the animation-shaped target (Robin levels_pull) */
        for (int p = 0; p < np; ++p) {
            int pp = w->pPar[p];
            if (pp < 0) continue;
            float tg[3], d[3];
            for (int k = 0; k < 3; ++k) {
                tg[k] = w->px[pp][k] + (w->pa[p][k] - w->pa[pp][k]);
                w->px[p][k] += (tg[k] - w->px[p][k]) * w->pPull[p];
                d[k] = tg[k] - w->px[p][k];
            }
            float L = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (L > w->pMaxlen[p]) {
                float over = (L - w->pMaxlen[p]) / fmaxf(L, 1e-12f);
                for (int k = 0; k < 3; ++k) w->px[p][k] += d[k] * over;
            }
        }
        /* iterate: contacts -> pin -> hard rest-length (Robin msp_frame core) */
        int gapPasses = 1;
        { const char *e = getenv("MMDCPP_GAPN"); if (e) { int v = atoi(e); if (v >= 0 && v <= 4) gapPasses = v; } }
        for (int it = 0; it <= w->iterations; ++it) {
            collide(w, cOffA, axisA, acc, phit);
            /* 1 cm back-hair/garment clearance. Runs on the pose baked at the end of the last
             * substep/frame (re-baking inside every iteration was measured to add jitter:
             * hair >150 mrad events 24 -> 45, flutter8 3 -> 20 - the box orientation chased
             * the very particle motion it was trying to separate from). */
            for (int gi = 0; gi < gapPasses; ++gi) hair_cloth_clearance(w, cOffA, axisA);
            for (int p = 0; p < np; ++p)
                if (w->pPar[p] < 0) for (int k = 0; k < 3; ++k) { w->px[p][k] = w->pa[p][k]; w->pxp[p][k] = w->pa[p][k]; }
            if (it == w->iterations) break;
            for (int p = 0; p < np; ++p) {
                int pp = w->pPar[p];
                if (pp < 0) continue; /* pinned roots follow the animation exactly */
                float ddx = w->px[pp][0] - w->px[p][0], ddy = w->px[pp][1] - w->px[p][1], ddz = w->px[pp][2] - w->px[p][2];
                float L = sqrtf(ddx * ddx + ddy * ddy + ddz * ddz);
                float f = (L - w->pRestLen[p]) / fmaxf(L, 1e-12f);
                w->px[p][0] += ddx * f; w->px[p][1] += ddy * f; w->px[p][2] += ddz * f;
            }
        }
        /* Upstream Robin has no hair-vs-cloth boxes: hair, skirt, ribbons and sleeves collide
         * only with the body capsules their groups name. The old extra hard box-gap passes
         * were removed here - they fought the cone/pull constraints and made strands shiver. */
    }

    /* fit bone rotations from particle directions and publish body state */
    bake_pose(w);

    /* velocities for stats (position based; no constraint feedback loops) */
    for (int i = 0; i < nb; ++i) {
        PhysicsBody *b = &w->bodies[i];
        if (b->invMass <= 0) { b->linearVelocity = v3_zero(); b->angularVelocity = v3_zero(); continue; }
        if (w->absorbedBy[i] >= 0) { b->linearVelocity = v3_zero(); b->angularVelocity = v3_zero(); continue; }
        int hp = w->hPart[i];
        if (hp >= 0) {
            /* old solver's contact damping, expressed for Verlet: on contact frames keep only
             * 35% of the frame displacement as velocity so push/length fights decay to a static
             * equilibrium instead of sustaining a limit cycle (this is what makes settle converge) */
            if (vlen(w->collisionShift[i]) > 1e-7f) {
                for (int k = 0; k < 3; ++k)
                    w->pxp[hp][k] = w->px[hp][k] - (w->px[hp][k] - w->pxp[hp][k]) * 0.35f;
            }
            b->linearVelocity = v3((w->px[hp][0] - w->pxp[hp][0]) / h,
                                   (w->px[hp][1] - w->pxp[hp][1]) / h,
                                   (w->px[hp][2] - w->pxp[hp][2]) / h);
        } else b->linearVelocity = v3_zero();
        Quat dq = q_normalize(q_mul(b->orientation, q_conj(prevOri[i])));
        b->angularVelocity = v3_mul(q_rotvec(dq), 1.0f / fmaxf(dt, 1e-6f));
        /* contact frames also damp the baked rotation delta (rotation comes from particle fits) */
        if (vlen(w->collisionShift[i]) > 1e-7f) {
            b->angularVelocity = v3_mul(b->angularVelocity, 0.72f);
        }
        float ls = vlen(b->linearVelocity); if (ls > 30.0f) b->linearVelocity = v3_mul(b->linearVelocity, 30.0f / ls);
        float as = vlen(b->angularVelocity); if (as > 25.0f) b->angularVelocity = v3_mul(b->angularVelocity, 25.0f / as);
        if (!vfinite(b->position) || !vfinite(b->linearVelocity) || !vfinite(b->angularVelocity) || !qfinite(b->orientation)) {
            b->position = b->restPosition; b->orientation = b->restOrientation;
            b->linearVelocity = v3_zero(); b->angularVelocity = v3_zero();
            w->nonFiniteRecoveries++;
            if (hp >= 0) { for (int k = 0; k < 3; ++k) { w->px[hp][k] = w->pxp[hp][k] = 0; } }
        }
    }
    /* welded satellites follow their host (unchanged behaviour) */
    for (int ci = 0; ci < w->counterCount; ++ci) {
        const CounterWeight *cw = &w->counterWeights[ci];
        PhysicsBody *A = &w->bodies[cw->bodyA], *B = &w->bodies[cw->bodyB];
        Vec3 centre = v3_add(A->position, q_rot(A->orientation, cw->localOffset));
        B->orientation = q_normalize(q_mul(A->orientation, cw->restRelative));
        /* publish the bone head, not the rigid-body centre (apply uses head semantics) */
        if (B->boneIndex >= 0 && B->boneIndex < w->model->boneCount)
            B->position = v3_sub(centre, q_rot(B->orientation, w->boneToCenterRest[cw->bodyB]));
        else B->position = centre;
    }
    /* particle NaN recovery */
    for (int p = 0; p < np; ++p) {
        if (!isfinite(w->px[p][0]) || !isfinite(w->px[p][1]) || !isfinite(w->px[p][2])) {
            int bone = w->pBone[p];
            Vec3 r;
            if (w->pIsTail[p]) {
                Vec3 off = q_rot(w->animRot[bone], v3(w->tailLoc[bone][0], w->tailLoc[bone][1], w->tailLoc[bone][2]));
                r = v3_add(v3(w->animPos[bone][0], w->animPos[bone][1], w->animPos[bone][2]), off);
            } else r = v3(w->animPos[bone][0], w->animPos[bone][1], w->animPos[bone][2]);
            w->px[p][0] = w->pxp[p][0] = r.x; w->px[p][1] = w->pxp[p][1] = r.y; w->px[p][2] = w->pxp[p][2] = r.z;
            w->nonFiniteRecoveries++;
        }
    }
    free(cOffA); free(axisA); free(acc); free(phit); free(prevOri); free(vel);
    w->steps++;
    if (getenv("MMDCPP_DBG") && (w->steps % 60 == 0 || w->steps < 5)) {
        float bv = 0; int bp = -1;
        for (int p = 0; p < np; ++p) {
            float vx = (w->px[p][0] - w->pxp[p][0]) / h, vy = (w->px[p][1] - w->pxp[p][1]) / h, vz = (w->px[p][2] - w->pxp[p][2]) / h;
            float sp = sqrtf(vx * vx + vy * vy + vz * vz);
            if (sp > bv) { bv = sp; bp = p; }
        }
        if (bp >= 0) {
            int bi = w->bodyOfPart[bp];
            fprintf(stderr, "[dbg] step=%d p=%d body=%d(%s) shape=%d mode=%d x=(%.3f,%.3f,%.3f) xp=(%.3f,%.3f,%.3f) v=%.2f par=%d tail=%d pull=%.3f rest=%.3f damp=%.3f grav=%d\n",
                    w->steps, bp, bi, w->bodies[bi].name ? w->bodies[bi].name : "?", w->bodies[bi].shape, w->bodies[bi].physicsMode,
                    w->px[bp][0], w->px[bp][1], w->px[bp][2], w->pxp[bp][0], w->pxp[bp][1], w->pxp[bp][2], bv,
                    w->pPar[bp], w->pIsTail[bp], w->pPull[bp], w->pRestLen[bp], w->pDamp[bp], w->pHasGrav[bp]);
            /* walk to chain root: is it pinned, and does the length hold? */
            int rt = bp, steps_up = 0;
            while (w->pPar[rt] >= 0 && steps_up++ < np) rt = w->pPar[rt];
            int pr = w->pPar[bp];
            float dph = -1;
            if (pr >= 0) { float dx = w->px[bp][0] - w->px[pr][0], dy = w->px[bp][1] - w->px[pr][1], dz = w->px[bp][2] - w->px[pr][2]; dph = sqrtf(dx * dx + dy * dy + dz * dz); }
            fprintf(stderr, "[dbg]   chainroot=%d par=%d |t-h|=%.3f rest=%.3f rootpx=(%.3f,%.3f,%.3f) rootpa=(%.3f,%.3f,%.3f) rootpar=%d depth0=%d\n",
                    rt, pr, dph, w->pRestLen[bp],
                    w->px[rt][0], w->px[rt][1], w->px[rt][2], w->pa[rt][0], w->pa[rt][1], w->pa[rt][2], w->pPar[rt], w->pDepth[bp]);
        }
    }
}

static float joint_pos_error(const PhysicsWorld *w, const JointData *j) {
    if (j->skip) return 0; const PhysicsBody *A = &w->bodies[j->rigidA], *B = &w->bodies[j->rigidB];
    Vec3 aA = v3_add(A->position, q_rot(A->orientation, j->localAnchorA)), aB = v3_add(B->position, q_rot(B->orientation, j->localAnchorB)); Vec3 err = v3_sub(aB, aA); Vec3 el = q_rot(q_conj(j->restJointOri), err);
    Vec3 allowed = v3(mc_clampf(el.x, j->posMin.x, j->posMax.x), mc_clampf(el.y, j->posMin.y, j->posMax.y), mc_clampf(el.z, j->posMin.z, j->posMax.z)); return vlen(v3_sub(allowed, el));
}
static float joint_angle_viol(const PhysicsWorld *w, const JointData *j) {
    if (j->skip) return 0; const PhysicsBody *A = &w->bodies[j->rigidA], *B = &w->bodies[j->rigidB]; Quat qRel = q_normalize(q_mul(q_conj(A->orientation), B->orientation)); Quat qd = q_normalize(q_mul(qRel, q_conj(j->restRelative))); Vec3 e = q_to_euler_xyz(qd); float v = 0;
    v = fmaxf(v, e.x < j->rotMin.x ? j->rotMin.x - e.x : (e.x > j->rotMax.x ? e.x - j->rotMax.x : 0)); v = fmaxf(v, e.y < j->rotMin.y ? j->rotMin.y - e.y : (e.y > j->rotMax.y ? e.y - j->rotMax.y : 0)); v = fmaxf(v, e.z < j->rotMin.z ? j->rotMin.z - e.z : (e.z > j->rotMax.z ? e.z - j->rotMax.z : 0)); return v;
}
PhysicsStats physics_stats(const PhysicsWorld *w) {
    PhysicsStats s; memset(&s, 0, sizeof s); s.joints = w->jointCount; s.steps = w->steps; s.gravity = w->gravityY; s.nonFiniteRecoveries = w->nonFiniteRecoveries; s.finite = 1; s.worstPositionJoint = s.worstAngleJoint = -1;
    for (int i = 0; i < w->bodyCount; ++i) { const PhysicsBody *b = &w->bodies[i]; if (pb_kinematic(b)) { s.kinematicBodies++; continue; } s.dynamicBodies++; float l = vlen(b->linearVelocity), a = vlen(b->angularVelocity), d = vlen(v3_sub(b->position, b->restPosition)); if (l > s.maxLinearSpeed) s.maxLinearSpeed = l; if (a > s.maxAngularSpeed) s.maxAngularSpeed = a; if (d > s.maxDisplacement) s.maxDisplacement = d; if (!vfinite(b->position) || !qfinite(b->orientation)) s.finite = 0; }
    for (int ji = 0; ji < w->jointCount; ++ji) { float pe = joint_pos_error(w, &w->joints[ji]); if (pe > s.maxJointPositionError) { s.maxJointPositionError = pe; s.worstPositionJoint = ji; } float av = joint_angle_viol(w, &w->joints[ji]); if (av > s.maxJointAngleViolation) { s.maxJointAngleViolation = av; s.worstAngleJoint = ji; } }
    for (int i = 0; i < w->bodyCount; ++i) { const PhysicsBody *b = &w->bodies[i]; if (pb_kinematic(b)) continue; for (int ci = 0; ci < w->colliderCount; ++ci) { const Collider *col = &w->colliders[ci]; const PhysicsBody *k = &w->bodies[col->bodyIndex]; if (!physics_mask_collides(b, k)) continue; Vec3 ac = v3_sub(b->position, col->center); float ab2 = v3_dot(col->axisHalf, col->axisHalf); float t = ab2 > 1e-12f ? mc_clampf(v3_dot(ac, col->axisHalf) / ab2, 0, 1) : 0; Vec3 closest = v3_add(col->center, v3_mul(col->axisHalf, t)); float pen = b->collisionRadius + col->radius - vlen(v3_sub(b->position, closest)); if (pen > s.maxPenetration) s.maxPenetration = pen; } float gp = b->collisionRadius - b->position.y; if (gp > s.maxPenetration) s.maxPenetration = gp; }
    return s;
}
