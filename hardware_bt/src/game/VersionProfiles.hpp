#pragma once
#include "Offsets.h"
#include <cstddef>
#include <cstring>

// Applied once on the main thread before any workers start.
namespace versions {
struct OffsetValues {
    std::uintptr_t GameFacade_TypeInfo;
    std::uintptr_t GameFacade;
    std::uintptr_t Staticfield;
    std::uintptr_t StaticGameFacade;
    std::uintptr_t BaseGame_HasInited;
    std::uintptr_t BaseGame_MatchEnd;
    std::uintptr_t MatchIsRunning;
    std::uintptr_t CurrentMatch;
    std::uintptr_t localPlayer;
    std::uintptr_t LocalPlayer;
    std::uintptr_t CurrentObserve;
    std::uintptr_t ObserverPlayer;
    std::uintptr_t Dictionary;
    std::uintptr_t DictionaryEntities;
    std::uintptr_t LDictionaryEntities;
    std::uintptr_t CameraBase;
    std::uintptr_t Camera;
    std::uintptr_t IntPtrCam;
    std::uintptr_t Matrix;
    std::uintptr_t FollowCamera;
    std::uintptr_t MainCameraTransform;
    std::uintptr_t Player_IsDead;
    std::uintptr_t Player_isdead;
    std::uintptr_t Player_Data;
    std::uintptr_t GetCurHP;
    std::uintptr_t GetCur;
    std::uintptr_t entryAddr;
    std::uintptr_t enemyList;
    std::uintptr_t HP;
    std::uintptr_t Health;
    std::uintptr_t IsClientBot;
    std::uintptr_t IsBot;
    std::uintptr_t NamePtr;
    std::uintptr_t Player_Name;
    std::uintptr_t AvatarManager;
    std::uintptr_t UmaAvatarSimple;
    std::uintptr_t Avatar;
    std::uintptr_t IsVisible;
    std::uintptr_t Avatar_IsVisible;
    std::uintptr_t UmaData;
    std::uintptr_t Avatar_Data;
    std::uintptr_t UmaData_IsTeam;
    std::uintptr_t Avatar_Data_IsTeam;
    std::uintptr_t AimRotation;
    std::uintptr_t Colider_Field;
    std::uintptr_t HedColider;
    std::uintptr_t aimInfo;
    std::uintptr_t startPos;
    std::uintptr_t raycast;
    std::uintptr_t isFiring;
    std::uintptr_t sAim1;
    std::uintptr_t sAim2;
    std::uintptr_t sAim3;
    std::uintptr_t sAim4;
    std::uintptr_t CallSetAimRotationCount;
    std::uintptr_t Head;
    std::uintptr_t Spine;
    std::uintptr_t Hip;
    std::uintptr_t Root;
    std::uintptr_t lHand;
    std::uintptr_t rHand;
    std::uintptr_t lElbow;
    std::uintptr_t rElbow;
    std::uintptr_t lShoulder;
    std::uintptr_t rShoulder;
    std::uintptr_t lAnkle;
    std::uintptr_t rAnkle;
    std::uintptr_t lToe;
    std::uintptr_t rToe;
    std::uintptr_t InventoryManager;
    std::uintptr_t Weapon;
    std::uintptr_t Player_ActiveUISightingWeapon;
    std::uintptr_t Player_WeaponOnHand;
    std::uintptr_t Item;
    std::uintptr_t WeaponComponent;
    std::uintptr_t ItemData;
    std::uintptr_t ItemData_WeaponId;
    std::uintptr_t NoRecoil;
    std::uintptr_t Weapon_Data;
    std::uintptr_t WeaponData_Type;
    std::uintptr_t WeaponData_AimType;
    std::uintptr_t WeaponType_Sniper;
    std::uintptr_t PhyXdata;
    std::uintptr_t maybeDead;
    std::uintptr_t isKnocked;
    std::uintptr_t GhostHack;
    std::uintptr_t PlayerAttributes;
    std::uintptr_t ShootNoReload;
    std::uintptr_t transformValue;
    std::uintptr_t transformObjValue;
    std::uintptr_t indexValue;
    std::uintptr_t matrixValue;
    std::uintptr_t matrixListValue;
    std::uintptr_t matrixIndicesValue;
    std::uintptr_t resultValue;
    std::uintptr_t tMatrixValue;
    std::uintptr_t Feet;
    std::uintptr_t CurrentGame;
    std::uintptr_t CurrentAimRotation;
};
struct Profile { const char* label; const char* version; const char* package; OffsetValues offsets; };

inline constexpr Profile MaxIndia {"MAX INDIA","2.133.1","com.dts.freefiremax",{
    0x0, // GameFacade_TypeInfo: current working MAX INDIA
    0x0, // GameFacade: current working MAX INDIA
    0xB8, // Staticfield: current working MAX INDIA
    0xB8, // StaticGameFacade: current working MAX INDIA
    0x80, // BaseGame_HasInited: current working MAX INDIA
    0x8C, // BaseGame_MatchEnd: current working MAX INDIA
    0x0, // MatchIsRunning: current working MAX INDIA
    0x90, // CurrentMatch: current working MAX INDIA
    0x0, // localPlayer: current working MAX INDIA
    0x0, // LocalPlayer: current working MAX INDIA
    0x100, // CurrentObserve: current working MAX INDIA
    0x30, // ObserverPlayer: current working MAX INDIA
    0x0, // Dictionary: current working MAX INDIA
    0x0, // DictionaryEntities: current working MAX INDIA
    0xC8, // LDictionaryEntities: current working MAX INDIA
    0xD8, // CameraBase: current working MAX INDIA
    0x20, // Camera: current working MAX INDIA
    0x10, // IntPtrCam: current working MAX INDIA
    0x0, // Matrix: current working MAX INDIA
    0x0, // FollowCamera: current working MAX INDIA
    0x3F0, // MainCameraTransform: current working MAX INDIA
    0x0, // Player_IsDead: current working MAX INDIA
    0x0, // Player_isdead: current working MAX INDIA
    0x70, // Player_Data: current working MAX INDIA
    0x70, // GetCurHP: current working MAX INDIA
    0x10, // GetCur: current working MAX INDIA
    0x18, // entryAddr: current working MAX INDIA
    0x10, // enemyList: current working MAX INDIA
    0x20, // HP: current working MAX INDIA
    0x0, // Health: current working MAX INDIA
    0x0, // IsClientBot: current working MAX INDIA
    0x0, // IsBot: current working MAX INDIA
    0x0, // NamePtr: current working MAX INDIA
    0x0, // Player_Name: current working MAX INDIA
    0x0, // AvatarManager: current working MAX INDIA
    0x0, // UmaAvatarSimple: current working MAX INDIA
    0x0, // Avatar: current working MAX INDIA
    0x0, // IsVisible: current working MAX INDIA
    0x0, // Avatar_IsVisible: current working MAX INDIA
    0x0, // UmaData: current working MAX INDIA
    0x0, // Avatar_Data: current working MAX INDIA
    0x81, // UmaData_IsTeam: current working MAX INDIA
    0x81, // Avatar_Data_IsTeam: current working MAX INDIA
    0x0, // AimRotation: current working MAX INDIA
    0x80, // Colider_Field: current working MAX INDIA
    0x740, // HedColider: current working MAX INDIA
    0x0, // aimInfo: current working MAX INDIA
    0x0, // startPos: current working MAX INDIA
    0x40, // raycast: current working MAX INDIA
    0x0, // isFiring: current working MAX INDIA
    0x0, // sAim1: current working MAX INDIA
    0x0, // sAim2: current working MAX INDIA
    0x0, // sAim3: current working MAX INDIA
    0x40, // sAim4: current working MAX INDIA
    0x79C, // CallSetAimRotationCount: current working MAX INDIA
    0x0, // Head: current working MAX INDIA
    0x0, // Spine: current working MAX INDIA
    0x0, // Hip: current working MAX INDIA
    0x0, // Root: current working MAX INDIA
    0x0, // lHand: current working MAX INDIA
    0x0, // rHand: current working MAX INDIA
    0x0, // lElbow: current working MAX INDIA
    0x0, // rElbow: current working MAX INDIA
    0x0, // lShoulder: current working MAX INDIA
    0x0, // rShoulder: current working MAX INDIA
    0x0, // lAnkle: current working MAX INDIA
    0x0, // rAnkle: current working MAX INDIA
    0x0, // lToe: current working MAX INDIA
    0x0, // rToe: current working MAX INDIA
    0x0, // InventoryManager: current working MAX INDIA
    0x608, // Weapon: current working MAX INDIA
    0x608, // Player_ActiveUISightingWeapon: current working MAX INDIA
    0x17E8, // Player_WeaponOnHand: current working MAX INDIA
    0x0, // Item: current working MAX INDIA
    0x0, // WeaponComponent: current working MAX INDIA
    0x28, // ItemData: current working MAX INDIA
    0x40, // ItemData_WeaponId: current working MAX INDIA
    0x0, // NoRecoil: current working MAX INDIA
    0x98, // Weapon_Data: current working MAX INDIA
    0x64, // WeaponData_Type: current working MAX INDIA
    0xC8, // WeaponData_AimType: current working MAX INDIA
    0x1, // WeaponType_Sniper: current working MAX INDIA
    0x1D60, // PhyXdata: current working MAX INDIA
    0x20, // maybeDead: current working MAX INDIA
    0x10, // isKnocked: current working MAX INDIA
    0x0, // GhostHack: current working MAX INDIA
    0x0, // PlayerAttributes: current working MAX INDIA
    0x0, // ShootNoReload: current working MAX INDIA
    0x0, // transformValue: current working MAX INDIA
    0x0, // transformObjValue: current working MAX INDIA
    0x0, // indexValue: current working MAX INDIA
    0x0, // matrixValue: current working MAX INDIA
    0x0, // matrixListValue: current working MAX INDIA
    0x0, // matrixIndicesValue: current working MAX INDIA
    0x0, // resultValue: current working MAX INDIA
    0x0, // tMatrixValue: current working MAX INDIA
    0x0, // Feet: current working MAX INDIA
    0x0, // CurrentGame: current working MAX INDIA
    0x1AA4, // CurrentAimRotation: current working MAX INDIA
}};


// MAX INDIA is the only supported target now; the other Free Fire
// package profiles were removed along with their offset tables.
inline constexpr const Profile* choices[]={&MaxIndia};
inline const Profile* selected=&MaxIndia;
inline const Profile* Get(int choice){return choice==1?choices[0]:nullptr;}
inline int ParseChoice(const char* text){
    if(!text)return 0;
    while(*text==' '||*text=='\t'||*text=='\r'||*text=='\n')++text;
    if(*text!='1')return 0;
    int choice=*text++-'0';
    while(*text==' '||*text=='\t'||*text=='\r'||*text=='\n')++text;
    return *text?0:choice;
}
inline bool MatchesCommandLine(const char* command,std::size_t bytes){
    if(!command)return false;
    const auto length=std::strlen(selected->package);
    return bytes>length&&std::memcmp(command,selected->package,length)==0&&command[length]=='\0';
}
inline bool Apply(int choice){
    const auto* profile=Get(choice);
    if(!profile||Offsets::IsNullified())return false;
    const auto& values=profile->offsets;


    Offsets::GameFacade_TypeInfo=values.GameFacade_TypeInfo;
    Offsets::GameFacade=values.GameFacade;
    Offsets::Staticfield=values.Staticfield;
    Offsets::StaticGameFacade=values.StaticGameFacade;
    Offsets::BaseGame_HasInited=values.BaseGame_HasInited;
    Offsets::BaseGame_MatchEnd=values.BaseGame_MatchEnd;
    Offsets::MatchIsRunning=values.MatchIsRunning;
    Offsets::CurrentMatch=values.CurrentMatch;
    Offsets::localPlayer=values.localPlayer;
    Offsets::LocalPlayer=values.LocalPlayer;
    Offsets::CurrentObserve=values.CurrentObserve;
    Offsets::ObserverPlayer=values.ObserverPlayer;
    Offsets::Dictionary=values.Dictionary;
    Offsets::DictionaryEntities=values.DictionaryEntities;
    Offsets::LDictionaryEntities=values.LDictionaryEntities;
    Offsets::CameraBase=values.CameraBase;
    Offsets::Camera=values.Camera;
    Offsets::IntPtrCam=values.IntPtrCam;
    Offsets::Matrix=values.Matrix;
    Offsets::FollowCamera=values.FollowCamera;
    Offsets::MainCameraTransform=values.MainCameraTransform;
    Offsets::Player_IsDead=values.Player_IsDead;
    Offsets::Player_isdead=values.Player_isdead;
    Offsets::Player_Data=values.Player_Data;
    Offsets::GetCurHP=values.GetCurHP;
    Offsets::GetCur=values.GetCur;
    Offsets::entryAddr=values.entryAddr;
    Offsets::enemyList=values.enemyList;
    Offsets::HP=values.HP;
    Offsets::Health=values.Health;
    Offsets::IsClientBot=values.IsClientBot;
    Offsets::IsBot=values.IsBot;
    Offsets::NamePtr=values.NamePtr;
    Offsets::Player_Name=values.Player_Name;
    Offsets::AvatarManager=values.AvatarManager;
    Offsets::UmaAvatarSimple=values.UmaAvatarSimple;
    Offsets::Avatar=values.Avatar;
    Offsets::IsVisible=values.IsVisible;
    Offsets::Avatar_IsVisible=values.Avatar_IsVisible;
    Offsets::UmaData=values.UmaData;
    Offsets::Avatar_Data=values.Avatar_Data;
    Offsets::UmaData_IsTeam=values.UmaData_IsTeam;
    Offsets::Avatar_Data_IsTeam=values.Avatar_Data_IsTeam;
    Offsets::AimRotation=values.AimRotation;
    Offsets::Colider_Field=values.Colider_Field;
    Offsets::HedColider=values.HedColider;
    Offsets::aimInfo=values.aimInfo;
    Offsets::startPos=values.startPos;
    Offsets::raycast=values.raycast;
    Offsets::isFiring=values.isFiring;
    Offsets::sAim1=values.sAim1;
    Offsets::sAim2=values.sAim2;
    Offsets::sAim3=values.sAim3;
    Offsets::sAim4=values.sAim4;
    Offsets::CallSetAimRotationCount=values.CallSetAimRotationCount;
    Offsets::Head=values.Head;
    Offsets::Spine=values.Spine;
    Offsets::Hip=values.Hip;
    Offsets::Root=values.Root;
    Offsets::lHand=values.lHand;
    Offsets::rHand=values.rHand;
    Offsets::lElbow=values.lElbow;
    Offsets::rElbow=values.rElbow;
    Offsets::lShoulder=values.lShoulder;
    Offsets::rShoulder=values.rShoulder;
    Offsets::lAnkle=values.lAnkle;
    Offsets::rAnkle=values.rAnkle;
    Offsets::lToe=values.lToe;
    Offsets::rToe=values.rToe;
    Offsets::InventoryManager=values.InventoryManager;
    Offsets::Weapon=values.Weapon;
    Offsets::Player_ActiveUISightingWeapon=values.Player_ActiveUISightingWeapon;
    Offsets::Player_WeaponOnHand=values.Player_WeaponOnHand;
    Offsets::Item=values.Item;
    Offsets::WeaponComponent=values.WeaponComponent;
    Offsets::ItemData=values.ItemData;
    Offsets::ItemData_WeaponId=values.ItemData_WeaponId;
    Offsets::NoRecoil=values.NoRecoil;
    Offsets::Weapon_Data=values.Weapon_Data;
    Offsets::WeaponData_Type=values.WeaponData_Type;
    Offsets::WeaponData_AimType=values.WeaponData_AimType;
    Offsets::WeaponType_Sniper=static_cast<int>(values.WeaponType_Sniper);
    Offsets::PhyXdata=values.PhyXdata;
    Offsets::maybeDead=values.maybeDead;
    Offsets::isKnocked=values.isKnocked;
    Offsets::GhostHack=values.GhostHack;
    Offsets::PlayerAttributes=values.PlayerAttributes;
    Offsets::ShootNoReload=values.ShootNoReload;
    Offsets::transformValue=values.transformValue;
    Offsets::transformObjValue=values.transformObjValue;
    Offsets::indexValue=values.indexValue;
    Offsets::matrixValue=values.matrixValue;
    Offsets::matrixListValue=values.matrixListValue;
    Offsets::matrixIndicesValue=values.matrixIndicesValue;
    Offsets::resultValue=values.resultValue;
    Offsets::tMatrixValue=values.tMatrixValue;
    Offsets::Feet=values.Feet;
    Offsets::CurrentGame=values.CurrentGame;
    Offsets::CurrentAimRotation=values.CurrentAimRotation;
    bone::HedColider=values.HedColider;
    bone::Head=values.Head;
    bone::Spine=values.Spine;
    bone::Hip=values.Hip;
    bone::Root=values.Root;
    bone::lHand=values.lHand;
    bone::rHand=values.rHand;
    bone::lElbow=values.lElbow;
    bone::rElbow=values.rElbow;
    bone::lShoulder=values.lShoulder;
    bone::rShoulder=values.rShoulder;
    bone::lAnkle=values.lAnkle;
    bone::rAnkle=values.rAnkle;
    bone::lToe=values.lToe;
    bone::rToe=values.rToe;
    selected=profile;
    return true;
}
}
