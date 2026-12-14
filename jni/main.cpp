#include <mod/amlmod.h>
#include <mod/logger.h>
#include <mod/config.h>
#include <cmath>
#include <cstdint>

MYMOD(net.custom.gangcarfollow, GangCarFollow, 1.0, CustomDev)
NEEDGAME(com.rockstargames.gtasa)

struct CVector {
    float x, y, z;
};

struct CMatrix {
    float right[3]; unsigned int flags;
    float up[3];    unsigned int pad1;
    float at[3];    unsigned int pad2;
    CVector pos;    unsigned int pad3;
};

struct CPlaceable {
    void* vtable;
    CVector m_vecPos;
    float m_fHeading;
    CMatrix* m_matrix;

    CVector GetPos() const {
        return m_matrix ? m_matrix->pos : m_vecPos;
    }
};

struct CEntity : public CPlaceable {};
struct CPhysical : public CEntity {};

struct CVehicle : public CPhysical {
    uint8_t* GetMaxPassengersPtr() {
        #ifdef AML32
            return reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(this) + 0x4A0);
        #else
            return reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(this) + 0x5C8);
        #endif
    }

    void* GetDriver() {
        #ifdef AML32
            return *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(this) + 0x464);
        #else
            return *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(this) + 0x580);
        #endif
    }

    uint32_t GetVehicleSubClass() {
        #ifdef AML32
            return *reinterpret_cast<uint32_t*>(reinterpret_cast<uintptr_t>(this) + 0x598);
        #else
            return *reinterpret_cast<uint32_t*>(reinterpret_cast<uintptr_t>(this) + 0x6E8);
        #endif
    }

    bool IsFourDoorCar() {
        if (GetVehicleSubClass() != 0) return false;
        return (*GetMaxPassengersPtr() >= 3);
    }
};

struct CTaskManager {
    void* m_aPrimaryTasks[5];
    void* m_aSecondaryTasks[6];
    void* m_pPed;
};

struct CPedIntelligence {
    void* m_pPed;
    CTaskManager m_TaskMgr;
};

struct CPed : public CPhysical {
    bool IsInVehicle() {
        #ifdef AML32
            uint32_t flags = *reinterpret_cast<uint32_t*>(reinterpret_cast<uintptr_t>(this) + 0x470);
        #else
            uint32_t flags = *reinterpret_cast<uint32_t*>(reinterpret_cast<uintptr_t>(this) + 0x590);
        #endif
        return (flags & (1 << 8)) != 0;
    }

    CVehicle* GetVehicle() {
        #ifdef AML32
            return *reinterpret_cast<CVehicle**>(reinterpret_cast<uintptr_t>(this) + 0x590);
        #else
            return *reinterpret_cast<CVehicle**>(reinterpret_cast<uintptr_t>(this) + 0x6D8);
        #endif
    }

    CPedIntelligence* GetIntelligence() {
        #ifdef AML32
            return *reinterpret_cast<CPedIntelligence**>(reinterpret_cast<uintptr_t>(this) + 0x480);
        #else
            return *reinterpret_cast<CPedIntelligence**>(reinterpret_cast<uintptr_t>(this) + 0x5A8);
        #endif
    }
};

template<typename T>
struct CPool {
    T* m_pObjects;
    uint8_t* m_byteMap;
    int32_t m_nSize;
    int32_t m_nFirstFree;
    bool m_bOwnsAllocations;
    bool m_bIsLocked;

    bool IsFreeSlotAtIndex(int idx) const {
        return (m_byteMap[idx] & 0x80) != 0;
    }

    T* GetAt(int idx) {
        if (idx < 0 || idx >= m_nSize || IsFreeSlotAtIndex(idx)) return nullptr;
        #ifdef AML32
            return reinterpret_cast<T*>(reinterpret_cast<uintptr_t>(m_pObjects) + (idx * 0xA18));
        #else
            return reinterpret_cast<T*>(reinterpret_cast<uintptr_t>(m_pObjects) + (idx * 0xC60));
        #endif
    }
};

uintptr_t pGTASA = 0;

CPed* (*FindPlayerPed)(int playerId) = nullptr;
CVehicle* (*FindPlayerVehicle)(int playerId, bool bIncludeRemote) = nullptr;
void* (*OperatorNew)(size_t size) = nullptr;

void* pPedGroups = nullptr;
CPed* (*CPedGroupMembership_GetMember)(void* membership, int slot) = nullptr;
int   (*CPedGroupMembership_CountMembers)(void* membership) = nullptr;

CPool<CVehicle>** ppVehiclePool = nullptr;

// Assinatura completa nativa do GTA SA Mobile
void (*CTaskComplexEnterCarAsDriver_Ctor)(void* self, CVehicle* pTargetVehicle) = nullptr;
void (*CTaskComplexCarDriveMission_Ctor)(void* self, CVehicle* pVehicle, CEntity* pTargetEntity, int nMission, int nDrivingStyle, float fCruiseSpeed) = nullptr;
void (*CTaskManager_SetTask)(CTaskManager* self, void* pTask, int nTaskPriority, bool bForceNewTask) = nullptr;

float GetDistance3D(const CVector& a, const CVector& b) {
    float dx = a.x - b.x;
    float dy = a.y - b.y;
    float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

CVehicle* FindNearestFourDoorCar(const CVector& center, float maxRadius, CVehicle* ignoreVeh) {
    if (!ppVehiclePool || !*ppVehiclePool) return nullptr;
    CPool<CVehicle>* pool = *ppVehiclePool;

    CVehicle* bestVeh = nullptr;
    float bestDist = maxRadius;

    for (int i = 0; i < pool->m_nSize; ++i) {
        CVehicle* veh = pool->GetAt(i);
        if (!veh || veh == ignoreVeh) continue;
        if (!veh->IsFourDoorCar()) continue;

        float dist = GetDistance3D(center, veh->GetPos());
        if (dist < bestDist) {
            bestDist = dist;
            bestVeh = veh;
        }
    }
    return bestVeh;
}

void UpdateGangCarBehavior() {
    if (!FindPlayerPed || !pPedGroups || !CPedGroupMembership_CountMembers || !CPedGroupMembership_GetMember) return;

    CPed* player = FindPlayerPed(0);
    if (!player) return;

    void* playerGroupMembership = pPedGroups;
    int memberCount = CPedGroupMembership_CountMembers(playerGroupMembership);

    if (memberCount < 4 || memberCount > 7) return;

    CVehicle* playerVeh = FindPlayerVehicle ? FindPlayerVehicle(0, false) : nullptr;
    CVector playerPos = player->GetPos();

    for (int i = 0; i < 7; ++i) {
        CPed* member = CPedGroupMembership_GetMember(playerGroupMembership, i);
        if (!member || member == player) continue;

        CPedIntelligence* intel = member->GetIntelligence();
        if (!intel) continue;

        void* currentTask = intel->m_TaskMgr.m_aPrimaryTasks[3];

        if (!member->IsInVehicle()) {
            if (currentTask != nullptr) continue;

            if (playerVeh != nullptr || GetDistance3D(member->GetPos(), playerPos) > 15.0f) {
                CVehicle* targetCar = FindNearestFourDoorCar(member->GetPos(), 35.0f, playerVeh);
                if (targetCar && OperatorNew && CTaskComplexEnterCarAsDriver_Ctor && CTaskManager_SetTask) {
                    void* enterTask = OperatorNew(0x80);
                    CTaskComplexEnterCarAsDriver_Ctor(enterTask, targetCar);
                    CTaskManager_SetTask(&intel->m_TaskMgr, enterTask, 3, true);
                }
            }
        } else {
            CVehicle* memberVeh = member->GetVehicle();
            if (memberVeh && memberVeh->GetDriver() == member) {
                if (currentTask == nullptr && OperatorNew && CTaskComplexCarDriveMission_Ctor && CTaskManager_SetTask) {
                    void* followTask = OperatorNew(0x90);
                    CTaskComplexCarDriveMission_Ctor(followTask, memberVeh, player, 10, 2, 35.0f);
                    CTaskManager_SetTask(&intel->m_TaskMgr, followTask, 3, true);
                }
            }
        }
    }
}

DECL_HOOKv(CGame_Process) {
    CGame_Process();

    static uint32_t frameCounter = 0;
    if (++frameCounter % 30 == 0) {
        UpdateGangCarBehavior();
    }
}

extern "C" void OnModLoad() {
    logger->SetTag("GangCarFollow");
    pGTASA = aml->GetLib("libGTASA.so");
    if (!pGTASA) {
        logger->Error("Falha ao localizar libGTASA.so!");
        return;
    }

    void* hGTASA = aml->GetLibHandle("libGTASA.so");

    SET_TO(FindPlayerPed, aml->GetSym(hGTASA, "_Z13FindPlayerPedi"));
    SET_TO(FindPlayerVehicle, aml->GetSym(hGTASA, "_Z17FindPlayerVehicleib"));
    SET_TO(OperatorNew, aml->GetSym(hGTASA, "_Znwj"));
    if (!OperatorNew) {
        SET_TO(OperatorNew, aml->GetSym(hGTASA, "_Znwm"));
    }

    SET_TO(pPedGroups, aml->GetSym(hGTASA, "_ZN10CPedGroups9ms_groupsE"));
    SET_TO(CPedGroupMembership_GetMember, aml->GetSym(hGTASA, "_ZN19CPedGroupMembership9GetMemberEi"));
    SET_TO(CPedGroupMembership_CountMembers, aml->GetSym(hGTASA, "_ZN19CPedGroupMembership12CountMembersEv"));
    SET_TO(ppVehiclePool, aml->GetSym(hGTASA, "_ZN6CPools15ms_pVehiclePoolE"));

    SET_TO(CTaskComplexEnterCarAsDriver_Ctor, aml->GetSym(hGTASA, "_ZN27CTaskComplexEnterCarAsDriverC2EP8CVehicle"));
    SET_TO(CTaskComplexCarDriveMission_Ctor, aml->GetSym(hGTASA, "_ZN27CTaskComplexCarDriveMissionC2EP8CVehicleP7CEntityiif"));
    SET_TO(CTaskManager_SetTask, aml->GetSym(hGTASA, "_ZN12CTaskManager7SetTaskEP5CTaskib"));

    uintptr_t pGameProcess = aml->GetSym(hGTASA, "_ZN5CGame7ProcessEv");
    if (pGameProcess) {
        HOOK(CGame_Process, pGameProcess);
        logger->Info("GangCarFollow carregado com sucesso!");
    } else {
        logger->Error("Simbolo _ZN5CGame7ProcessEv nao encontrado!");
    }
}
