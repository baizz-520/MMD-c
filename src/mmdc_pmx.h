// mmdc-c - pure C11 PMX 2.0/2.1 model loader
#ifndef MMDC_PMX_H
#define MMDC_PMX_H
#include "mmdc_math.h"

typedef struct PmxVertex {
    Vec3 position, normal;
    Vec2 uv;
    uint8_t weightType;
    int32_t bones[4];
    float weights[4];
    float edgeScale;
} PmxVertex;
typedef struct PmxMaterial {
    char *name, *nameEn;
    float diffuse[4], specular[3], specularStrength, ambient[3];
    uint8_t drawFlags;
    float edgeColor[4], edgeSize;
    int32_t textureIndex, sphereIndex, toonIndex;
    uint8_t sphereMode, toonFlag;
    char *memo;
    int32_t indexCount, indexOffset;
} PmxMaterial;
typedef struct PmxIkLink {
    int32_t bone;
    uint8_t hasLimit;
    Vec3 limitMin, limitMax;
} PmxIkLink;
typedef struct PmxBone {
    char *name, *nameEn;
    Vec3 position;
    int32_t parent, layer;
    uint16_t flags;
    uint8_t tailIsBone;
    int32_t tailBone;
    Vec3 tailOffset;
    uint8_t hasInherit;
    int32_t inheritParent;
    float inheritRate;
    uint8_t hasFixedAxis, hasLocalAxis;
    Vec3 fixedAxis, localX, localZ;
    uint8_t hasIk;
    int32_t ikTarget, ikLoopCount;
    float ikLimit;
    PmxIkLink *ikLinks;
    int ikLinkCount;
} PmxBone;
typedef struct PmxRigidBody {
    char *name, *nameEn;
    int32_t boneIndex;
    uint8_t group, shape, physicsMode;
    uint16_t nonCollisionMask;
    Vec3 size, position, rotation;
    float mass, linearDamping, angularDamping, restitution, friction;
} PmxRigidBody;
typedef struct PmxJoint {
    char *name, *nameEn;
    uint8_t type;
    int32_t rigidA, rigidB;
    Vec3 position, rotation, posMin, posMax, rotMin, rotMax, springPos, springRot;
} PmxJoint;
typedef struct PmxVertMorphOffset { uint32_t vertexIndex; Vec3 offset; } PmxVertMorphOffset;
typedef struct PmxMatMorphOffset {
    int32_t materialIndex;
    uint8_t operation;
    float diffuse[4], specular[3], specularStrength, ambient[3], edgeColor[4], edgeSize;
    float texTint[4], sphereTint[4], toonTint[4];
} PmxMatMorphOffset;
typedef struct PmxMorph {
    char *name, *nameEn;
    uint8_t panel, type;
    PmxVertMorphOffset *vertexOffsets; int vertexCount;
    PmxMatMorphOffset *materialOffsets; int materialCount;
} PmxMorph;

typedef struct PmxModel {
    float version;
    uint8_t encoding, additionalUVCount;
    char *name, *nameEn, *comment, *commentEn;
    PmxVertex *vertices; int vertexCount;
    uint32_t *indices; int indexCount;
    char **texturePaths; int textureCount;
    PmxMaterial *materials; int materialCount;
    PmxBone *bones; int boneCount;
    PmxMorph *morphs; int morphCount;
    PmxRigidBody *rigidBodies; int rigidBodyCount;
    PmxJoint *joints; int jointCount;
    int displayFrameCount;
    char **warnings; int warningCount, warningCap;
} PmxModel;

int pmx_load(PmxModel *m, const wchar_t *path, char *err, size_t errCap);
int pmx_load_mem(PmxModel *m, const uint8_t *data, size_t size, char *err, size_t errCap);
void pmx_free(PmxModel *m);
#endif
