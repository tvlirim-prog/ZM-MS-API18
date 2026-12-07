/**
 * =============================================================================
 * CS2Fixes
 * Copyright (C) 2023-2025 Source2ZE
 * =============================================================================
 *
 * This program is free software; you can redistribute it and/or modify it under
 * the terms of the GNU General Public License, version 3.0, as published by the
 * Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along with
 * this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "usermessages.pb.h"

#include "commands.h"
#include "adminsystem.h"
#include <ctime>
#include <map>
#include "ctimer.h"
#include "customio.h"
#include "engine2/igameeventsystem.h"
#include "engine2/ivengineserver2.h"
#include "entity/cgamerules.h"
#include "entity/customhudlayout.h"
#include "entity/cparticlesystem.h"
#include "entity/cteam.h"
#include "entity/lights.h"
#include "entity/services.h"
#include "eventlistener.h"
#include "filesystem/ifilesystem.h"
#include "hud_manager.h"
#include "leader.h"
#include "networksystem/inetworkmessages.h"
#include "playermanager.h"
#include "recipientfilters.h"
#include "engine2/serversideclient.h"
#include "tier0/vprof.h"
#include "user_preferences.h"
#include "utils/entity.h"
#include "vendor/nlohmann/json.hpp"
#include "zombiemod.h"
#include "zmms_v4.h"
#include <fstream>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include "sphereentity.h"

#include "tier0/memdbgon.h"

void ZM_Infect(CCSPlayerController* pAttackerController, CCSPlayerController* pVictimController, bool bDontBroadcast);
void ZM_Cure(CCSPlayerController* pTargetController);
void ZM_EndRound(int iTeamNum);
void ZM_FinishRound(int iTeamNum);
static void ZM_NightfallZombieHit(CCSPlayerController* attacker, CCSPlayerPawn* victim, int damage);
void ZM_SetupCTeams();
void ZM_ResetHumanModelCache();
bool ZM_IsTeamAlive(int iTeamNum);
static void ZM_RemoveZombieRedVision(int slot);

EZMRoundState g_ZMRoundState = EZMRoundState::ROUND_START;
static bool g_bRespawnEnabled = true;
static CHandle<CBaseEntity> g_hRespawnToggler;
static CHandle<CTeam> g_hTeamCT;
static CHandle<CTeam> g_hTeamT;
static CHandle<CBarnLight> g_hZombieRedVisionLights[64];

// NIGHTFALL V6 special infection rounds. Engine owns damage and win conditions.
enum class ZMSpecialRound { NONE, DEMON, NEMESIS, GHOUL, SWARM };
// Admin selection is consumed by the same countdown as an automatic outbreak.
static int g_queuedOutbreak = -1;
static uint64 g_queuedTarget = 0;
static ZMSpecialRound g_ZMSpecialRound = ZMSpecialRound::NONE;
static CHandle<CCSPlayerController> g_ZMSpecialController;
CConVar<bool> g_cvarZMSpecialRounds("zmms_special_rounds", FCVAR_NONE, "Enable Demon, Nemesis and Ghoul rounds", true);
CConVar<int> g_cvarZMSpecialChance("zmms_special_chance", FCVAR_NONE, "Chance of a special infection round in percent", 12, true, 0, true, 100);
CConVar<int> g_cvarZMSpecialMinPlayers("zmms_special_min_players", FCVAR_NONE, "Minimum living human candidates for special rounds", 6, true, 2, true, 64);
CConVar<int> g_cvarZMMotherBonusHP("zmms_mother_bonus_hp", FCVAR_NONE, "Extra HP for the primary mother using their preferred zombie class", 1000, true, 0, true, 10000);


extern CZRPlayerClassManager* g_pZRPlayerClassManager;
extern ZRWeaponConfig* g_pZRWeaponConfig;
extern ZRHitgroupConfig* g_pZRHitgroupConfig;
extern std::vector<ZEPlayerHandle> g_MotherZombies;
extern CConVar<int> g_cvarFlashLightEnable;

CConVar<bool> g_cvarZMEnable("zm_enable", (FCVAR_REPLICATED | FCVAR_SPONLY | FCVAR_NOTIFY), "ZombieMod enabled or not.", false, ConVarZMEnableChange);
CConVar<CUtlString> g_cvarZMVersion("zm_version", (FCVAR_REPLICATED | FCVAR_SPONLY | FCVAR_NOTIFY), "ZombieMod version", "4.2.1-API18-port");
CConVar<CUtlString> g_cvarZMHumanWinOverlayParticle("zm_human_win_overlay_particle", FCVAR_NONE, "Screenspace particle to display when human win", "");
CConVar<CUtlString> g_cvarZMZombieWinOverlayParticle("zm_zombie_win_overlay_particle", FCVAR_NONE, "Screenspace particle to display when zombie win", "");
CConVar<int> g_cvarZMInfectSpawnType("zm_infect_spawn_type", FCVAR_NONE, "Type of Mother Zombies Spawn [0 = MZ spawn where they stand, 1 = MZ get teleported back to spawn on being picked]", (int)EZMSpawnType::ZM_IN_PLACE, true, 0, true, 1);
CConVar<bool> g_cvarZMInfectSpawnWarning("zm_infect_spawn_warning", FCVAR_NONE, "Whether to warn players of zombies spawning between humans", false);
CConVar<float> g_cvarZMKnockbackScale("zm_knockback_scale", FCVAR_NONE, "Global knockback scale", 5.0f);
CConVar<float> g_cvarZMMoanInterval("zm_sounds_moan_interval", FCVAR_NONE, "How often in seconds should zombies moan", 13.0f, true, 0.0f, false, 0.0f);
CConVar<bool> g_cvarZMInfectShake("zm_infect_shake", FCVAR_NONE, "Whether to shake a player's view on infect", true);
CConVar<float> g_cvarZMInfectShakeAmplitude("zm_infect_shake_amp", FCVAR_NONE, "Amplitude of shaking effect", 15.0f, true, 0.0f, true, 16.0f);
CConVar<float> g_cvarZMInfectShakeFrequency("zm_infect_shake_frequency", FCVAR_NONE, "Frequency of shaking effect", 2.0f, true, 0.0f, false, 0.0f);
CConVar<float> g_cvarZMInfectShakeDuration("zm_infect_shake_duration", FCVAR_NONE, "Duration of shaking effect", 5.0f, true, 0.0f, false, 0.0f);
CConVar<int> g_cvarZMInfectSpawnMZRatio("zm_infect_spawn_mz_ratio", FCVAR_NONE, "Compatibility ratio setting; initial outbreak uses the native 1/2/3 player threshold system", 7, true, 1, true, 64);
CConVar<int> g_cvarZMInfectSpawnMinCount("zm_infect_spawn_mz_min_count", FCVAR_NONE, "Minimum amount of Mother Zombies to be spawned at round start", 1, true, 0, false, 0);
CConVar<int> g_cvarZMMZImmunityReduction("zm_mz_immunity_reduction", FCVAR_NONE, "How much mz immunity to reduce for each player per round (0-100)", 20, true, 0, true, 100);
CConVar<float> g_cvarZMRespawnDelay("zm_respawn_delay", FCVAR_NONE, "Time before a zombie is automatically respawned, -1 disables this. Note that maps can still manually respawn at any time", 5.0f, true, -1.0f, false, 0.0f);
CConVar<int> g_cvarZMInfectSpawnTimeMin("zm_infect_spawn_time_min", FCVAR_NONE, "Minimum time in which Mother Zombies should be picked, after round start", 10, true, 0, false, 0);
CConVar<int> g_cvarZMInfectSpawnTimeMax("zm_infect_spawn_time_max", FCVAR_NONE, "Maximum time in which Mother Zombies should be picked, after round start", 10, true, 1, false, 0);
CConVar<int> g_cvarZMGroanChance("zm_sounds_groan_chance", FCVAR_NONE, "How likely should a zombie groan whenever they take damage (1 / N)", 5, true, 1, false, 0);
CConVar<bool> g_cvarZMNapalmGrenades("zm_napalm_enable", FCVAR_NONE, "Whether to use napalm grenades", true);
CConVar<float> g_cvarZMNapalmDuration("zm_napalm_burn_duration", FCVAR_NONE, "How long in seconds should zombies burn from napalm grenades", 5.0f, true, 0.0f, false, 0.0f);
CConVar<float> g_cvarZMNapalmFullDamage("zm_napalm_full_damage", FCVAR_NONE, "The amount of damage needed to apply full burn duration for napalm grenades (max grenade damage is 99)", 50.0f, true, 0.0f, true, 99.0f);
CConVar<float> g_cvarZMDamageCashScale("zm_damage_cash_scale", FCVAR_NONE, "Legacy damage cash multiplier (0 uses the cheaper ZM.MS economy)", 0.0f, true, 0.0f, false, 100.0f);
CConVar<int> g_cvarZMDefaultWinnerTeam("zm_default_winner_team", FCVAR_NONE, "Which team wins when time ran out [1 = Draw, 2 = Zombies, 3 = Humans]", CS_TEAM_SPECTATOR, true, 1, true, 3);
CConVar<bool> g_cvarZMZteleHuman("zm_ztele_allow_humans", FCVAR_NONE, "Whether to allow humans to use zmtele", false);
CConVar<bool> g_cvarZMZteleZombie("zm_ztele_allow_zombies", FCVAR_NONE, "Whether to allow zombies to use zmtele", false);
CConVar<float> g_cvarZMMaxZteleDistance("zm_ztele_max_distance", FCVAR_NONE, "Maximum distance players are allowed to move after starting ztele", 150.0f, true, 0.0f, false, 0.0f);
CConVar<bool> g_cvarZMTeleHumanAfter("zm_ztele_human_after", FCVAR_NONE, "Allow humans to use ZTele after the mother zombie has spawned. 0 means always allowed.", true);
CConVar<bool> g_cvarZMTeleHumanBefore("zm_ztele_human_before", FCVAR_NONE, "Allow humans to use ZTele before the mother zombie has spawned.", true);
CConVar<float> g_cvarZMTeleDelayZombie("zm_ztele_delay_zombie", FCVAR_NONE, "Time between using ZTele command and teleportation for zombies. [Dependency: zm_ztele_allow_zombies]", 3.0f, true, 1.0f, true, 100.0f);
CConVar<float> g_cvarZMTeleDelayHuman("zm_ztele_delay_human", FCVAR_NONE, "Time between using ZTele command and teleportation for humans. [Dependency: zm_ztele_allow_humans & zm_ztele_human_(before)/(after)]", 3.0f, true, 1.0f, true, 100.0f);
CConVar<int> g_cvarZMTeleMaxZombie("zm_ztele_max_zombie", FCVAR_NONE, "Max number of times a zombie is allowed to use ZTele per round. [Dependency: zm_ztele_allow_zombies]", 3, true, 0, true, 30);
CConVar<int> g_cvarZMTeleMaxHuman("zm_ztele_max_human", FCVAR_NONE, "Max number of times a human is allowed to use ZTele per round. [Dependency: zm_ztele_allow_humans & zm_ztele_human_(before)/(after)]", 1, true, 0, true, 30);
CConVar<bool> g_cvarZMInfiniteAmmo("zm_infinite_ammo", FCVAR_NONE, "Whether or not ammo gets set to 999 in the mag after first reload.", false);
CConVar<int> g_cvarZMInfiniteAmmoTotal("zm_infinite_ammo_total", FCVAR_NONE, "The total amount of actual bullets to count as 'infinite'.", 9999, true, 999, true, 99999);
CConVar<bool> g_cvarZMUserPresToFile("zm_user_prefs_to_file", FCVAR_NONE, "Whether to save user prefs to a file if cs2f_user_prefs_api is not set [Folder on server needs to be read/writeable by the game and is game/csgo/addons/cs2fixes/data]", true);

CConVar<int> g_cvarZMInfectReward("zm_infect_reward", FCVAR_NONE, "Money reward when a zombie infects a human.", 16, true, 0, true, 16000);
CConVar<bool> g_cvarZMRunWithBots("zm_run_with_bots", FCVAR_NONE, "When true, the server will end rounds as normal when only bots exist in the server.", false);

CConVar<bool> g_cvarZMFreezeGrenades("zm_freeze_grenades", FCVAR_NONE, "When enabled, decoy grenades freeze people in the freeze radius.", false);
CConVar<int> g_cvarZMFreezeRadius("zm_freeze_radius", FCVAR_NONE, "When freeze grenades are enabled, what radius to freeze zombies.", 200, true, 1, true, 1000);
CConVar<float> g_cvarZMFreezeTime("zm_freeze_time", FCVAR_NONE, "When freeze grenades are enabled, how long to freeze them.", 4.0f, true, 1.0f, true, 60.0f);
CConVar<bool> g_cvarZMFreezeLaser("zm_freeze_laser_radius", FCVAR_NONE, "When freeze grenades are enabled, whether or not to show the laser around the radius.", true);
// NIGHTFALL V5.8: world-space effects for ice and fire, separate from HUD.
CConVar<bool> g_cvarZMFrostFX("zmms_frost_fx", FCVAR_NONE, "Draw frost shockwaves and ice cages around frozen zombies", true);
CConVar<bool> g_cvarZMFrostAudio("zmms_frost_audio", FCVAR_NONE, "Play NIGHTFALL frost impact audio when Workshop V5.8 is mounted", true);
CConVar<bool> g_cvarZMNapalmFX("zmms_napalm_fx", FCVAR_NONE, "Draw warm flare effects around zombies burning from human grenades", true);
static int g_ZMFrostEpoch[MAX_PLAYERS]{};
static float g_ZMNapalmVisualAt[MAX_PLAYERS]{};
static float g_ZMNapalmLastAudioAt = -100.f;
static void ZM_DrawNapalmImpact(const Vector& origin);
CConVar<bool> g_cvarZMInfectCountdown("zm_infect_countdown", FCVAR_NONE, "Show a center-screen initial infection countdown once per second without chat spam.", true);
CConVar<bool> g_cvarZMNightfallWorkshop("zmms_workshop_menu", FCVAR_NONE, "Enable native ZM.MS NIGHTFALL Panorama when the Workshop addon is mounted", false);
CConVar<bool> g_cvarZMBlockRadios("zmms_block_radio_commands", FCVAR_NONE, "Block player radio messages while preserving player pings", true);
CConVar<bool> g_cvarZMMenuSounds("zmms_menu_sounds", FCVAR_NONE, "Play mounted NIGHTFALL Workshop menu click sounds", true);
CConVar<bool> g_cvarZMNoDamagePunch("zmms_no_bullet_aimpunch", FCVAR_NONE, "Suppress bullet-hit aim punch, not gun recoil", true);
CConVar<bool> g_cvarZMNoGroundGuns("zmms_no_ground_guns", FCVAR_NONE, "Automatically remove dropped guns from the ground", true);
CConVar<bool> g_cvarZMWeaponPerks("zmms_weapon_perks", FCVAR_NONE, "Enable purchased per-player unlimited-clip and no-recoil perks", true);
CConVar<bool> g_cvarZMFreeRoundGuns("zmms_free_round_guns", FCVAR_NONE, "Human rifle and pistol selection costs no money", true);
CConVar<int> g_cvarZMReserveAmmo("zmms_reserve_ammo", FCVAR_NONE, "Minimum firearm reserve ammunition granted on equip (0 disables)", 1111, true, 0, true, 9999);
CConVar<bool> g_cvarZMRoundWinSounds("zmms_round_win_sounds", FCVAR_NONE, "Play the bundled distinct zombie/human victory sound events", true);
CConVar<bool> g_cvarZMUserAudio("zmms_user_audio", FCVAR_NONE, "Play countdown and music from the mounted NIGHTFALL Workshop", true);
CConVar<bool> g_cvarZMUserFightMusic("zmms_user_fight_music", FCVAR_NONE, "Play quiet round fighting music after infection", true);
// Safe server-side emitter: every client hears a UI cue from their own pawn,
// not a distant origin or a missing observer entity.
static void ZM_UserAudioAll(const char* event)
{
    if(!g_cvarZMUserAudio.Get() || !g_cvarZMNightfallWorkshop.Get() || !GetGlobals())return;
    for(int i=0;i<GetGlobals()->maxClients;i++)
    {
        auto* player=CCSPlayerController::FromSlot(i);
        if(!player || !player->IsConnected() || player->IsBot())continue;
        auto* pawn=player->GetPlayerPawn();
        if(pawn)
        {
            // One private sound per client, no doubling/echo from teammates.
            CSingleRecipientFilter recipient(player->GetPlayerSlot());
            pawn->EmitSoundFilter(recipient,event);
        }
    }
}
static void ZM_UserAudioOne(CCSPlayerController* player,const char* event)
{
    if(!player || !player->IsConnected() || !g_cvarZMUserAudio.Get() || !g_cvarZMNightfallWorkshop.Get())return;
    auto* pawn=player->GetPlayerPawn();
    if(pawn)
    {
        // One private sound per client, no doubling/echo from teammates.
        CSingleRecipientFilter recipient(player->GetPlayerSlot());
        pawn->EmitSoundFilter(recipient,event);
    }
}

// HUD state belongs to the server, not client Panorama. Round timers own the countdown.
static int g_NightfallInfectionRemaining = 0;
static int g_NightfallWinnerTeam = CS_TEAM_NONE;
static int g_NightfallLastStatusTick = -1;
static float g_NightfallOutbreakUntil = 0.f;
static float g_NightfallOutbreakShowAt = 0.f;
// Center-screen infection sequence: orange 10..1, red outbreak, red first zombie.
static std::string g_NightfallOutbreakLead;
static std::string g_NightfallOutbreakPlayer;
static int g_NightfallOutbreakEpoch = 0;

static constexpr float kNightfallOutbreakTotalSeconds = 5.8f;
static float g_NightfallWinnerUntil = 0.f;
static bool ZM_NightfallReady();
static void ZM_NightfallNotifyInfection(CCSPlayerController* p);
static void ZM_NightfallPushHud();
static void ZM_NightfallCloseAll();
static void ZM_NightfallOnClientJoin(int slot);
static float ZM_SpecialItemThink();
static bool g_ZMUnlimitedClip[MAX_PLAYERS]{};
static bool g_ZMNoRecoil[MAX_PLAYERS]{};
// NIGHTFALL V5.7: prevent changing free loadout more than once per round.
static bool g_ZMRifleChosen[MAX_PLAYERS]{};
static unsigned g_paidMask[MAX_PLAYERS]{};
static std::map<uint64,unsigned> g_roundPurchases;
static bool g_visionOff[MAX_PLAYERS]{};
static bool g_safe = false;
bool ZM_IsMenuOpen(int slot);
static void StartPaidWeaponSystem();
static void ZM_ClearPaidShots();
static void ZM_PrecacheExtraWeapons(IEntityResourceManifest* manifest);
static bool g_ZMPistolChosen[MAX_PLAYERS]{};
static int g_ZMAdrenalineUsed[MAX_PLAYERS]{};
static bool g_ZMAdrenalineActive[MAX_PLAYERS]{};
static float g_ZMAdrenalineBaseSpeed[MAX_PLAYERS]{};
static float g_ZMAdrenalineExpires[MAX_PLAYERS]{};
static constexpr int kZMAdrenalineMaxUses=5;

CConVar<int> g_cvarZMInfectSpawnMinCountReq("zm_infect_min_count_req", FCVAR_NONE, "Minimum amount of Players required to spawn Mother Zombies at round start", 2, true, 0, false, 0);

void ZM_Precache(IEntityResourceManifest* pResourceManifest)
{
	g_pZRPlayerClassManager->LoadPlayerClass(EZRGameMode::GAMEMODE_ZM);
	g_pZRPlayerClassManager->PrecacheModels(pResourceManifest);
	ZM_PrecacheExtraWeapons(pResourceManifest);

	pResourceManifest->AddResource(g_cvarZMHumanWinOverlayParticle.Get().String());
	pResourceManifest->AddResource(g_cvarZMZombieWinOverlayParticle.Get().String());

	pResourceManifest->AddResource("soundevents/soundevents_zr.vsndevts");
	pResourceManifest->AddResource("soundevents/soundevents_zm.vsndevts");
	// Additional Workshop soundevents and sound assets must be mounted client-side.
	if (g_cvarZMNightfallWorkshop.Get())
		pResourceManifest->AddResource("soundevents/soundevents_addon.vsndevts");
}

void ZM_OnLevelInit()
{
	ZM_ResetHumanModelCache();
    g_queuedOutbreak = -1;
    g_queuedTarget = 0;
	g_ZMSpecialRound = ZMSpecialRound::NONE;
	g_ZMSpecialController = CHandle<CCSPlayerController>();
	g_ZMRoundState = EZMRoundState::ROUND_START;
	g_cvarEnableCommands.Set(true); // Enable ZM.MS menu commands

	// Delay one tick to override any .cfg's
	CTimer::Create(0.02f, TIMERFLAG_MAP, []() {
		// Here we force some cvars that are necessary for the gamemode
		g_pEngineServer2->ServerCommand("mp_give_player_c4 0");
		g_pEngineServer2->ServerCommand("mp_friendlyfire 0");
		g_pEngineServer2->ServerCommand("mp_ignore_round_win_conditions 1");
		// Necessary to fix bots kicked/joining infinitely when forced to CT https://github.com/Source2ZE/ZombieReborn/issues/64
		g_pEngineServer2->ServerCommand("bot_quota_mode fill");
		g_pEngineServer2->ServerCommand("mp_autoteambalance 0");
        // Built-in per-team collision: pass standing teammates, boost heads,
        // and keep opposing teams solid; do not use global debris noblock.
        g_pEngineServer2->ServerCommand("mp_solid_teammates 2");
        g_pEngineServer2->ServerCommand("mp_solid_enemies 1");
        // Small wallet; guns remain free and shops use ZM.MS money.
        g_pEngineServer2->ServerCommand("mp_startmoney 25");
        g_pEngineServer2->ServerCommand("mp_maxmoney 150");
        g_pEngineServer2->ServerCommand("mp_afterroundmoney 0");
		g_pEngineServer2->ServerCommand("mp_maxrounds 0");
		g_pEngineServer2->ServerCommand("mp_winlimit 0");
		g_pEngineServer2->ServerCommand("mp_halftime 0");
		g_pEngineServer2->ServerCommand("mp_match_can_clinch 0");
		g_pEngineServer2->ServerCommand("mp_timelimit 30");
		g_pEngineServer2->ServerCommand("sv_ignoregrenaderadio 1");
		g_pEngineServer2->ServerCommand("mp_warmup_end");
		g_cvarEnableCommands.Set(true); // Must run after the config is applied.

		return -1.0f;
	});

	g_pZRWeaponConfig->LoadWeaponConfig(EZRGameMode::GAMEMODE_ZM);
	g_pZRHitgroupConfig->LoadHitgroupConfig(EZRGameMode::GAMEMODE_ZM);
	ZM_SetupCTeams();
}

void ZM_RespawnAll()
{
	if (!GetGlobals())
		return;

	for (int i = 0; i < GetGlobals()->maxClients; i++)
	{
		CCSPlayerController* pController = CCSPlayerController::FromSlot(i);

		if (!pController || pController->m_bIsHLTV || (pController->m_iTeamNum() != CS_TEAM_CT && pController->m_iTeamNum() != CS_TEAM_T))
			continue;

		ZEPlayer* pPlayer = pController->GetZEPlayer();
		if (pPlayer)
		{
			pPlayer->SetHumanTeleUsages(0);
			pPlayer->SetZombieTeleUsages(0);
			pPlayer->SetHitsFromZombies(0);
			pPlayer->SetFrozen(false);
		}

		pController->Respawn();

	}
}

void ZM_ToggleRespawn(bool force = false, bool value = false)
{
	if (g_ZMRoundState == EZMRoundState::POST_INFECTION && g_ZMSpecialRound != ZMSpecialRound::NONE) return;
	if ((!force && !g_bRespawnEnabled) || (force && value))
	{
		g_bRespawnEnabled = true;
		ZM_RespawnAll();
	}
	else
	{
		g_bRespawnEnabled = false;
		ZM_CheckTeamWinConditions(CS_TEAM_CT);
	}
}

void ZM_OnRoundPrestart(IGameEvent* pEvent)
{
	// Gamerules may not be available earlier, so easiest to just enforce this here
	if (g_pGameRules)
	{
		g_pGameRules->m_iMaxNumCTs = 64;
		g_pGameRules->m_iMaxNumTerrorists = 64;
	}

	g_ZMRoundState = EZMRoundState::ROUND_START;
	ZMMS_ResetRound();
	ZM_ToggleRespawn(true, true);
	for (int slot = 0; slot < 64; ++slot)
		ZM_RemoveZombieRedVision(slot);

	if (!GetGlobals())
		return;

	for (int i = 0; i < GetGlobals()->maxClients; i++)
	{
		CCSPlayerController* pController = CCSPlayerController::FromSlot(i);

		if (!pController || pController->m_bIsHLTV)
			continue;

		// Only do this for Ts, ignore CTs and specs
		if (pController->m_iTeamNum() == CS_TEAM_T)
			pController->SwitchTeam(CS_TEAM_CT);

		CCSPlayerPawn* pPawn = pController->GetPlayerPawn();

		// Prevent damage that occurs between now and when the round restart is finished
		// Somehow CT filtered nukes can apply damage during the round restart (all within CCSGameRules::RestartRound)
		// And if everyone was a zombie at this moment, they will all die and trigger ANOTHER round restart which breaks everything
		if (pPawn)
			pPawn->m_bTakesDamage = false;
	}

	g_MotherZombies.clear();
}

void ZM_SetupRespawnToggler()
{
	CEntityKeyValues* pKeyValues = g_pEntitySystem->CreateEntityKeyValues();
	pKeyValues->SetString("targetname", "zr_toggle_respawn");

	CBaseEntity* relay = g_pEntitySystem->SpawnEntityByClassname<CBaseEntity>("logic_relay", pKeyValues);
	if (relay)
		g_hRespawnToggler = relay->GetHandle();
}

void ZM_SetupCTeams()
{
	CTeam* pTeam = nullptr;
	while (nullptr != (pTeam = (CTeam*)UTIL_FindEntityByClassname(pTeam, "cs_team_manager")))
		if (pTeam->m_iTeamNum() == CS_TEAM_CT)
			g_hTeamCT = pTeam->GetHandle();
		else if (pTeam->m_iTeamNum() == CS_TEAM_T)
			g_hTeamT = pTeam->GetHandle();
}

static void ZM_NightfallStartRound();
void ZM_OnRoundStart(IGameEvent* pEvent)
{
	g_ZMSpecialRound = ZMSpecialRound::NONE;
	g_ZMSpecialController = CHandle<CCSPlayerController>();
    ZM_SetupRespawnToggler();
    g_safe = false;
    g_roundPurchases.clear();
    StartPaidWeaponSystem();
	ZM_NightfallStartRound();
    CTimer::Create(0.3f,TIMERFLAG_MAP|TIMERFLAG_ROUND,[](){
        if(g_ZMRoundState==EZMRoundState::ROUND_START) ZM_UserAudioAll("nightfall.round.start");
        return -1.f;
    });
    CTimer::Create(0.09f,TIMERFLAG_MAP|TIMERFLAG_ROUND,[](){
        if(!GetGlobals())return 0.09f;
        for(int slot=0;slot<GetGlobals()->maxClients;slot++)
        {
            auto* player=CCSPlayerController::FromSlot(slot);
            auto* pawn=player?player->GetPlayerPawn():nullptr;
            if(!player || !player->IsConnected() || !pawn || !pawn->IsAlive() ||
               (player->m_iTeamNum()!=CS_TEAM_CT && player->m_iTeamNum()!=CS_TEAM_T) ||
               !pawn->m_pMovementServices)continue;
            auto* buttons=pawn->m_pMovementServices->m_nButtons().m_pButtonStates();
            if(buttons && (buttons[0]&IN_USE) && !(pawn->m_fFlags()&FL_ONGROUND))
            {
                Vector velocity=pawn->m_vecAbsVelocity();
                if(velocity.z < -120.0f)
                {
                    velocity.z=-120.0f;
                    pawn->SetAbsVelocity(velocity);
                    pawn->m_vecAbsVelocity()=velocity;
                }
            }
        }
        return 0.09f;
    });
    CTimer::Create(42.0f,TIMERFLAG_MAP|TIMERFLAG_ROUND,[](){
        if(g_ZMRoundState==EZMRoundState::ROUND_END)return -1.0f;
        if(g_ZMRoundState==EZMRoundState::POST_INFECTION && g_cvarZMUserAudio.Get())
        {
            for(int slot=0;slot<GetGlobals()->maxClients;slot++)
            {
                auto* player=CCSPlayerController::FromSlot(slot);
                if(player && player->IsConnected() && player->m_iTeamNum()==CS_TEAM_T &&
                   player->GetPlayerPawn() && player->GetPlayerPawn()->IsAlive() && !player->IsBot())
                {
                    CSingleRecipientFilter recipient(player->GetPlayerSlot());
                    player->GetPlayerPawn()->EmitSoundFilter(recipient,"zmms.audio.ambience");
                }
            }
        }
        return 42.0f;
    });
    // Persistent round count for active humans/zombies; spectators do not count.
    if(GetGlobals() && g_pUserPreferencesSystem)
    {
        for(int i=0;i<GetGlobals()->maxClients;i++)
        {
            auto* player=CCSPlayerController::FromSlot(i);
            if(!player || !player->IsConnected() || player->IsBot() ||
               (player->m_iTeamNum()!=CS_TEAM_CT && player->m_iTeamNum()!=CS_TEAM_T)) continue;
            auto* ze=player->GetZEPlayer();
            if(ze && ze->IsAuthenticated())
            {
                const int prev=g_pUserPreferencesSystem->GetPreferenceInt(i,"zmms_profile_rounds",0);
                g_pUserPreferencesSystem->SetPreferenceInt(i,"zmms_profile_rounds",std::clamp(prev+1,0,100000000));
            }
        }
    }
	ClientPrintAll(HUD_PRINTTALK, ZM_PREFIX "The game is \x05Humans vs. Zombies\x01, the goal for zombies is to infect all humans by knifing them.");

	if (g_cvarZMInfectSpawnWarning.Get() && g_cvarZMInfectSpawnType.Get() == (int)EZMSpawnType::ZM_IN_PLACE)
		ClientPrintAll(HUD_PRINTTALK, ZM_PREFIX "Classic spawn is enabled! Zombies will be \x07spawning between humans\x01!");

	if (!GetGlobals())
		return;

	for (int i = 0; i < GetGlobals()->maxClients; i++)
	{
		CCSPlayerController* pController = CCSPlayerController::FromSlot(i);

		if (!pController)
			continue;

		ZEPlayer* pPlayer = pController->GetZEPlayer();
		if (pPlayer)
		{
			pPlayer->SetHumanTeleUsages(0);
			pPlayer->SetZombieTeleUsages(0);
			pPlayer->SetHitsFromZombies(0);
			pPlayer->SetFrozen(false);
		}

		CCSPlayerPawn* pPawn = pController->GetPlayerPawn();

		// Now we can enable damage back
		if (pPawn)
			pPawn->m_bTakesDamage = true;
	}
}

void ZM_OnPlayerSpawn(CCSPlayerController* pController)
{
    if (!pController || !pController->GetPlayerPawn()) return;
	// delay infection a bit
	bool bInfect = g_ZMRoundState == EZMRoundState::POST_INFECTION &&
		g_ZMSpecialRound != ZMSpecialRound::DEMON && g_ZMSpecialRound != ZMSpecialRound::NEMESIS;

	// We're infecting this guy with a delay, disable all damage as they have 100 hp until then
	// also set team immediately in case the spawn teleport is team filtered
	if (bInfect)
	{
		pController->GetPawn()->m_bTakesDamage(false);
		pController->SwitchTeam(CS_TEAM_T);
	}
	else
	{
		pController->SwitchTeam(CS_TEAM_CT);
	}

	CHandle<CCSPlayerController> handle = pController->GetHandle();
	CTimer::Create(0.05f, TIMERFLAG_MAP | TIMERFLAG_ROUND, [handle, bInfect]() {
		CCSPlayerController* pController = (CCSPlayerController*)handle.Get();
		if (!pController || !pController->IsConnected() || !pController->GetPlayerPawn() || !pController->GetPlayerPawn()->IsAlive())
			return -1.0f;
		if (bInfect)
			ZM_Infect(pController, pController, true);
		else
			ZM_Cure(pController);
		return -1.0f;
	});
}

void ZM_ApplyKnockback(CCSPlayerPawn* pHuman, CCSPlayerPawn* pVictim, float flDamage, const char* szWeapon, int hitgroup, float classknockback)
{
	std::shared_ptr<ZRWeapon> pWeapon = g_pZRWeaponConfig->FindWeapon(szWeapon);
	std::shared_ptr<ZRHitgroup> pHitgroup = g_pZRHitgroupConfig->FindHitgroupIndex(hitgroup);
	// player shouldn't be able to pick up that weapon in the first place, but just in case
	if (!pWeapon || g_cvarZMKnockbackScale.Get()<=0.0f)
		return;
	float flWeaponKnockbackScale = pWeapon->flKnockback;
	float flHitgroupKnockbackScale = 1.0f;

	if (pHitgroup)
		flHitgroupKnockbackScale = pHitgroup->flKnockback;

	Vector vecKnockback;
	AngleVectors(pHuman->m_angEyeAngles(), &vecKnockback);
	vecKnockback *= (flDamage * g_cvarZMKnockbackScale.Get() * flWeaponKnockbackScale * flHitgroupKnockbackScale * classknockback);
	pVictim->m_vecAbsVelocity = pVictim->m_vecAbsVelocity() + vecKnockback;
}

void ZM_ApplyKnockbackExplosion(CBaseEntity* pProjectile, CCSPlayerPawn* pVictim, int iDamage, bool bMolotov)
{
	std::shared_ptr<ZRWeapon> pWeapon = g_pZRWeaponConfig->FindWeapon(pProjectile->GetClassname());
	if (!pWeapon || g_cvarZMKnockbackScale.Get()<=0.0f)
		return;
	float flWeaponKnockbackScale = pWeapon->flKnockback;

	Vector vecDisplacement = pVictim->GetAbsOrigin() - pProjectile->GetAbsOrigin();
	vecDisplacement.z += 36;
	VectorNormalize(vecDisplacement);
	Vector vecKnockback = vecDisplacement;

	if (bMolotov)
		vecKnockback.z = 0;

	vecKnockback *= (iDamage * g_cvarZMKnockbackScale.Get() * flWeaponKnockbackScale);
	pVictim->m_vecAbsVelocity = pVictim->m_vecAbsVelocity() + vecKnockback;
}

void ZM_FakePlayerDeath(CCSPlayerController* pAttackerController, CCSPlayerController* pVictimController, const char* szWeapon, bool bDontBroadcast)
{
	if (!pVictimController->m_bPawnIsAlive())
		return;

	IGameEvent* pEvent = g_gameEventManager->CreateEvent("player_death");

	if (!pEvent)
		return;

	pEvent->SetPlayer("userid", pVictimController->GetPlayerSlot());
	pEvent->SetPlayer("attacker", pAttackerController->GetPlayerSlot());
	pEvent->SetInt("assister", 65535);
	pEvent->SetInt("assister_pawn", -1);
	pEvent->SetString("weapon", szWeapon);
	pEvent->SetBool("infected", true);

	g_gameEventManager->FireEvent(pEvent, bDontBroadcast);
}

void ZM_StripAndGiveKnife(CCSPlayerPawn* pPawn)
{
	CCSPlayer_ItemServices* pItemServices = pPawn->m_pItemServices();
	CCSPlayer_WeaponServices* pWeaponServices = pPawn->m_pWeaponServices();

	// it can sometimes be null when player joined on the very first round?
	if (!pItemServices || !pWeaponServices)
		return;

	pPawn->DropMapWeapons();
	pItemServices->StripPlayerWeapons(true);

	if (pPawn->m_iTeamNum == CS_TEAM_T)
	{
		pItemServices->GiveNamedItem("weapon_knife_t");
	}
	else if (pPawn->m_iTeamNum == CS_TEAM_CT)
	{
		pItemServices->GiveNamedItem("weapon_knife");

		ConVarRefAbstract mp_free_armor("mp_free_armor");

		if (mp_free_armor.GetInt() == 1 || g_cvarFreeArmor.GetInt() == 1)
			pItemServices->GiveNamedItem("item_kevlar");
		else if (mp_free_armor.GetInt() == 2 || g_cvarFreeArmor.GetInt() == 2)
			pItemServices->GiveNamedItem("item_assaultsuit");
	}

	CUtlVector<CHandle<CBasePlayerWeapon>>* weapons = pWeaponServices->m_hMyWeapons();

	FOR_EACH_VEC(*weapons, i)
	{
		CBasePlayerWeapon* pWeapon = (*weapons)[i].Get();

		if (pWeapon && pWeapon->GetWeaponVData()->m_GearSlot() == GEAR_SLOT_KNIFE)
		{
			// Normally this isn't necessary, but there's a small window if infected right after throwing a grenade where this is needed
			pWeaponServices->SelectItem(pWeapon);
			break;
		}
	}
}


static void ZM_RemoveZombieRedVision(int slot)
{
	if (slot < 0 || slot >= 64)
		return;

	if (CBarnLight* pLight = g_hZombieRedVisionLights[slot].Get())
		pLight->Remove();
	g_hZombieRedVisionLights[slot].Set(nullptr);
}

static void ZM_EnsureZombieRedVision(CCSPlayerPawn* pPawn, int slot)
{
	if (!pPawn || slot < 0 || slot >= 64 || g_hZombieRedVisionLights[slot].Get())
		return;

	CEntityKeyValues* pKeyValues = g_pEntitySystem->CreateEntityKeyValues();
	pKeyValues->SetBool("enabled", true);
	pKeyValues->SetColor("color", Color(255, 32, 24));
	pKeyValues->SetFloat("brightness", 1.0f);
	pKeyValues->SetFloat("range", 850.0f);
	pKeyValues->SetFloat("soft_x", 1.0f);
	pKeyValues->SetFloat("soft_y", 1.0f);
	pKeyValues->SetFloat("skirt", 0.7f);
	pKeyValues->SetFloat("skirt_near", 0.25f);
	pKeyValues->SetVector("size_params", Vector(80.0f, 80.0f, 0.02f));
	pKeyValues->SetInt("castshadows", 0);
	pKeyValues->SetInt("directlight", 3);

	CBarnLight* pLight = g_pEntitySystem->SpawnEntityByClassname<CBarnLight>("light_barn", pKeyValues);
	if (!pLight)
		return;

	// Attach a local red-radius light at the zombie's eye level. It is ordinary
	// world lighting, so walls still block it; this does not create a through-wall glow.
	Vector origin = pPawn->GetAbsOrigin();
	origin.z += 64.0f;
	QAngle angles = pPawn->m_angEyeAngles();
	pLight->Teleport(&origin, &angles, nullptr);
	pLight->SetParent(pPawn);
	
	g_hZombieRedVisionLights[slot].Set(pLight);
}

static void ZM_SetZombieKnifeViewmodelHidden(CCSPlayerPawn* pPawn, bool hidden)
{
	if (!pPawn)
		return;

	CCSPlayer_WeaponServices* pWeaponServices = pPawn->m_pWeaponServices();
	if (pWeaponServices)
	{
		CUtlVector<CHandle<CBasePlayerWeapon>>* weapons = pWeaponServices->m_hMyWeapons();
		FOR_EACH_VEC(*weapons, i)
		{
			CBasePlayerWeapon* pWeapon = (*weapons)[i].Get();
			if (!pWeapon || !pWeapon->GetWeaponVData() || pWeapon->GetWeaponVData()->m_GearSlot() != GEAR_SLOT_KNIFE)
				continue;

			CBaseModelEntity* pWeaponModel = static_cast<CBaseModelEntity*>(pWeapon);
			Color weaponColor = pWeaponModel->m_clrRender();
			pWeaponModel->m_clrRender = Color(weaponColor.r(), weaponColor.g(), weaponColor.b(), hidden ? 0 : 255);
		}
	}

	// CS2 keeps the first-person viewmodel in CCSPlayer_ViewModelServices,
	// separately from the world weapon model. Match it to its knife so the
	// zombie keeps the arms but the knife itself is hidden.
	static const int viewModelServicesOffset = schema::GetOffset(
		"CCSPlayerPawnBase", hash_32_fnv1a_const("CCSPlayerPawnBase"),
		"m_pViewModelServices", hash_32_fnv1a_const("m_pViewModelServices")).offset;
	if (viewModelServicesOffset <= 0) return;
	void* pViewModelServices = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(pPawn) + viewModelServicesOffset);
	if (!pViewModelServices)
		return;

	static const int viewModelsOffset = schema::GetOffset(
		"CCSPlayer_ViewModelServices", hash_32_fnv1a_const("CCSPlayer_ViewModelServices"),
		"m_hViewModel", hash_32_fnv1a_const("m_hViewModel")).offset;
	if(viewModelsOffset<=0) return;
	auto* viewModels = reinterpret_cast<CHandle<CBaseEntity>*>(reinterpret_cast<uintptr_t>(pViewModelServices) + viewModelsOffset);

	static const int viewModelWeaponOffset = schema::GetOffset(
		"CBaseViewModel", hash_32_fnv1a_const("CBaseViewModel"),
		"m_hWeapon", hash_32_fnv1a_const("m_hWeapon")).offset;
	if(viewModelsOffset<=0 || viewModelWeaponOffset<=0) return;
	for (int i = 0; i < 1; ++i)
	{
		CBaseEntity* pViewModelEntity = viewModels[i].Get();
		if (!pViewModelEntity)
			continue;

		auto* hViewModelWeapon = reinterpret_cast<CHandle<CBasePlayerWeapon>*>(
			reinterpret_cast<uintptr_t>(pViewModelEntity) + viewModelWeaponOffset);
		CBasePlayerWeapon* pViewModelWeapon = hViewModelWeapon->Get();
		if (!pViewModelWeapon || !pViewModelWeapon->GetWeaponVData() ||
			pViewModelWeapon->GetWeaponVData()->m_GearSlot() != GEAR_SLOT_KNIFE)
			continue;

		CBaseModelEntity* pViewModel = static_cast<CBaseModelEntity*>(pViewModelEntity);
		Color viewModelColor = pViewModel->m_clrRender();
		pViewModel->m_clrRender = Color(viewModelColor.r(), viewModelColor.g(), viewModelColor.b(), hidden ? 0 : 255);
	}
}

static void ZM_StartZombiePresentationTimer(CCSPlayerController* pController)
{
	ZEPlayer* pZEPlayer = pController ? pController->GetZEPlayer() : nullptr;
	if (!pZEPlayer)
		return;

	g_visionOff[pController->GetPlayerSlot()] = false;
	ZEPlayerHandle hPlayer = pZEPlayer->GetHandle();
	CTimer::Create(0.1f, TIMERFLAG_MAP | TIMERFLAG_ROUND, [hPlayer]() {
		if (!hPlayer.IsValid() || !hPlayer.Get()->IsInfected())
		{
			if (hPlayer.IsValid())
				ZM_RemoveZombieRedVision(hPlayer.GetPlayerSlot());
			return -1.0f;
		}

		CCSPlayerController* pZombie = CCSPlayerController::FromSlot(hPlayer.GetPlayerSlot());
		CCSPlayerPawn* pPawn = pZombie ? pZombie->GetPlayerPawn() : nullptr;
		if (!pPawn || !pPawn->IsAlive() || pPawn->m_iTeamNum() != CS_TEAM_T)
		{
			ZM_RemoveZombieRedVision(hPlayer.GetPlayerSlot());
			return 0.25f;
		}

		ZM_SetZombieKnifeViewmodelHidden(pPawn, true);
		if (!g_visionOff[hPlayer.GetPlayerSlot()]) ZM_EnsureZombieRedVision(pPawn, hPlayer.GetPlayerSlot());
		return 0.25f;
	});
}

void ZM_Cure(CCSPlayerController* pTargetController)
{
	if (pTargetController->m_iTeamNum() == CS_TEAM_T)
		pTargetController->SwitchTeam(CS_TEAM_CT);

	ZEPlayer* pZEPlayer = pTargetController->GetZEPlayer();

	if (pZEPlayer)
		pZEPlayer->SetInfectState(false);

	CCSPlayerPawn* pTargetPawn = (CCSPlayerPawn*)pTargetController->GetPawn();
	if (!pTargetPawn)
		return;

	g_pZRPlayerClassManager->ApplyPreferredOrDefaultHumanClass(pTargetPawn);
	ZM_RemoveZombieRedVision(pTargetController->GetPlayerSlot());
	ZM_SetZombieKnifeViewmodelHidden(pTargetPawn, false);
}

float ZM_MoanTimer(ZEPlayerHandle hPlayer)
{
	if (!hPlayer.IsValid())
		return -1.f;

	if (!hPlayer.Get()->IsInfected())
		return -1.f;

	CCSPlayerPawn* pPawn = CCSPlayerController::FromSlot(hPlayer.GetPlayerSlot())->GetPlayerPawn();

	if (!pPawn || pPawn->m_iTeamNum == CS_TEAM_CT)
		return -1.f;

	// This guy is dead but still infected, and corpses are quiet
	if (!pPawn->IsAlive())
		return g_cvarZMMoanInterval.Get();

	pPawn->EmitSound("zr.amb.zombie_voice_idle");

	return g_cvarZMMoanInterval.Get();
}

void ZM_InfectShake(CCSPlayerController* pController)
{
	if (!pController || !pController->IsConnected() || pController->IsBot() || !g_cvarZMInfectShake.Get())
		return;

	NetMessageInfo_t* pNetMsg = g_pNetworkMessages->FindNetworkMessagePartial("Shake");

	auto data = pNetMsg->AllocateMessage()->ToPB<CUserMessageShake>();

	data->set_duration(g_cvarZMInfectShakeDuration.Get());
	data->set_frequency(g_cvarZMInfectShakeFrequency.Get());
	data->set_amplitude(g_cvarZMInfectShakeAmplitude.Get());
	data->set_command(0);

	CSingleRecipientFilter filter(pController->GetPlayerSlot());
	g_gameEventSystem->PostEventAbstract(-1, false, &filter, pNetMsg, data, 0);

	delete data;
}

std::vector<SpawnPoint*> ZM_GetSpawns()
{
	std::vector<SpawnPoint*> spawns;

	if (!g_pGameRules)
		return spawns;

	auto ctSpawns = g_pGameRules->m_CTSpawnPoints();
	auto tSpawns = g_pGameRules->m_TerroristSpawnPoints();

	FOR_EACH_VEC(*ctSpawns, i)
	{
		SpawnPoint* pSpawn = (*ctSpawns)[i].Get();

		if (pSpawn)
			spawns.push_back(pSpawn);
	}

	FOR_EACH_VEC(*tSpawns, i)
	{
		SpawnPoint* pSpawn = (*tSpawns)[i].Get();

		if (pSpawn)
			spawns.push_back(pSpawn);
	}

	if (!spawns.size())
		Panic("There are no spawns!\n");

	return spawns;
}

void ZM_Infect(CCSPlayerController* pAttackerController, CCSPlayerController* pVictimController, bool bDontBroadcast)
{
	if (g_ZMRoundState == EZMRoundState::ROUND_END)
		return;
	// This can be null if the victim disconnected right before getting hit AND someone joined in their place immediately, thus replacing the controller
	if (!pVictimController)
		return;

	const bool wasHuman = pVictimController->m_iTeamNum() == CS_TEAM_CT;
	if (wasHuman)
		pVictimController->SwitchTeam(CS_TEAM_T);

	if (wasHuman && !bDontBroadcast && pAttackerController && pAttackerController != pVictimController)
	{
		if (pAttackerController->m_pInGameMoneyServices)
		{
			const int oldMoney = pAttackerController->m_pInGameMoneyServices->m_iAccount;
			const int newMoney = std::clamp(oldMoney + g_cvarZMInfectReward.Get(),0,16000);
			pAttackerController->m_pInGameMoneyServices->m_iAccount = newMoney;
			ZMMS_RecordInfection(pAttackerController, newMoney-oldMoney);
		}
		// Award the infecting zombie one scoreboard point even if wallet services are unavailable.
		pAttackerController->AddScore(1);
	}
	ZM_CheckTeamWinConditions(CS_TEAM_T);

	ZM_FakePlayerDeath(pAttackerController, pVictimController, "world", bDontBroadcast); // Keep the killer attribution but use the skull/world killfeed icon.

	CCSPlayerPawn* pVictimPawn = (CCSPlayerPawn*)pVictimController->GetPawn();
	if (!pVictimPawn)
		return;

	ZEPlayer* pAttacker = pAttackerController ? pAttackerController->GetZEPlayer() : nullptr;
	if (pAttacker)
	{
		int health = 0;
		std::shared_ptr<ZRClass> activeClass = pAttacker->GetActiveZRClass();
		if (activeClass && activeClass->iTeam == CS_TEAM_T)
			health = static_pointer_cast<ZRZombieClass>(activeClass)->iHealthOnZombification;

		if (health > 0)
		{
			CCSPlayerPawn* pAttackerPawn = (CCSPlayerPawn*)pAttackerController->GetPawn();
			if (!pAttackerPawn)
				return;

			if (pAttackerPawn->m_iHealth() < pAttackerPawn->m_iMaxHealth())
			{
				int iHealth = pAttackerPawn->m_iHealth() + health;
				pAttackerPawn->m_iHealth = pAttackerPawn->m_iMaxHealth() < iHealth ? pAttackerPawn->m_iMaxHealth() : iHealth;
			}
		}
	}

	// We disabled damage due to the delayed infection, restore
	pVictimPawn->m_bTakesDamage(true);

	if (g_cvarZMUserAudio.Get() && g_cvarZMNightfallWorkshop.Get())
		ZM_UserAudioAll("zmms.audio.infection");
	else
		pVictimPawn->EmitSound("zr.amb.scream");

	ZM_StripAndGiveKnife(pVictimPawn);

	g_pZRPlayerClassManager->ApplyPreferredOrDefaultZombieClass(pVictimPawn);

	ZM_InfectShake(pVictimController);

	ZEPlayer* pZEPlayer = pVictimController->GetZEPlayer();

	if (pZEPlayer && !pZEPlayer->IsInfected())
	{
		pZEPlayer->SetInfectState(true);
		ZM_StartZombiePresentationTimer(pVictimController);
		if (wasHuman && !bDontBroadcast)
		{
			if (ZM_NightfallReady())
				ZM_NightfallNotifyInfection(pVictimController);
			else
				SendHudMessage(pZEPlayer, 3, EHudPriority::InfectionNotice, "<span color='#FF6B6B'>YOU ARE INFECTED</span>");
		}

		ZEPlayerHandle hPlayer = pZEPlayer->GetHandle();
		if (g_cvarZMMoanInterval.Get() > 1.f)
			CTimer::Create(rand() % (int)g_cvarZMMoanInterval.Get(), TIMERFLAG_MAP | TIMERFLAG_ROUND, [hPlayer]() { return ZM_MoanTimer(hPlayer); });
	}
}

void ZM_InfectMotherZombie(CCSPlayerController* pVictimController, std::vector<SpawnPoint*> spawns, bool bPrimaryMother = true)
{
    if (!pVictimController || !pVictimController->GetZEPlayer()) return;
	CCSPlayerPawn* pVictimPawn = (CCSPlayerPawn*)pVictimController->GetPawn();
	if (!pVictimPawn)
		return;

	pVictimController->SwitchTeam(CS_TEAM_T);

	ZM_FakePlayerDeath(pVictimController, pVictimController, "knife", true); // not sent to clients

	ZM_StripAndGiveKnife(pVictimPawn);

	// pick random spawn point
	if (g_cvarZMInfectSpawnType.Get() == (int)EZMSpawnType::ZM_RESPAWN && !spawns.empty())
	{
		int randomindex = rand() % spawns.size();
		Vector origin = spawns[randomindex]->GetAbsOrigin();
		QAngle rotation = spawns[randomindex]->GetAbsRotation();

		pVictimPawn->Teleport(&origin, &rotation, &vec3_origin);
	}

	if (g_cvarZMUserAudio.Get() && g_cvarZMNightfallWorkshop.Get())
		ZM_UserAudioAll("zmms.audio.infection");
	else
		pVictimPawn->EmitSound("zr.amb.scream");

	// Mother uses the actual player-selected zombie model/attributes.
	g_pZRPlayerClassManager->ApplyPreferredOrDefaultZombieClass(pVictimPawn);
	if (bPrimaryMother && g_cvarZMMotherBonusHP.Get() > 0)
	{
		pVictimPawn->m_iMaxHealth = pVictimPawn->m_iMaxHealth() + g_cvarZMMotherBonusHP.Get();
		pVictimPawn->m_iHealth = pVictimPawn->m_iMaxHealth();
	}

	ZM_InfectShake(pVictimController);

	ZEPlayer* pZEPlayer = pVictimController->GetZEPlayer();

	if (!pZEPlayer) return;
	pZEPlayer->SetInfectState(true);
	ZM_StartZombiePresentationTimer(pVictimController);
	if (ZM_NightfallReady())
		ZM_NightfallNotifyInfection(pVictimController);
	else
		SendHudMessage(pZEPlayer, 3, EHudPriority::InfectionNotice, "<span color='#FF6B6B'>YOU ARE INFECTED</span>");

	ZEPlayerHandle hPlayer = pZEPlayer->GetHandle();
	if (g_cvarZMMoanInterval.Get() > 1.f)
		CTimer::Create(rand() % (int)g_cvarZMMoanInterval.Get(), TIMERFLAG_MAP | TIMERFLAG_ROUND, [hPlayer]() { return ZM_MoanTimer(hPlayer); });

	if (bPrimaryMother)
	{
		g_MotherZombies.push_back(hPlayer);
		ZMMS_RewardMother(pVictimController);
	}
}

// Player names are displayed as plain text in Panorama and escaped for the
// native HTML HUD fallback. Only trusted server code chooses the messages.
static std::string ZM_NightfallCleanName(std::string name)
{
    if (name.empty()) name = "A PLAYER";
    for (char& c : name)
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    if (name.size() > 48) name.resize(48);
    return name;
}
static void ZM_NightfallAnnounceOutbreak(const char* headline, const char* name, const char* suffix)
{
    g_NightfallOutbreakLead = headline ? headline : "INFECTION HAS STARTED!!!";
    const std::string first = ZM_NightfallCleanName(name ? name : "");
    g_NightfallOutbreakPlayer = name ? first + " " + (suffix ? suffix : "IS THE FIRST ZOMBIE") : "";
    g_NightfallOutbreakShowAt = g_flUniversalTime;
    g_NightfallOutbreakUntil = g_flUniversalTime + kNightfallOutbreakTotalSeconds;
    g_NightfallInfectionRemaining = 0;
    g_NightfallLastStatusTick = -1;
    ++g_NightfallOutbreakEpoch;
    if (ZM_NightfallReady())
    {
        ZM_NightfallPushHud();
        return;
    }
    const auto title = EscapeHTMLSpecialCharacters(g_NightfallOutbreakLead);
    const auto playerLine = EscapeHTMLSpecialCharacters(g_NightfallOutbreakPlayer);
    SendHudMessageAll(5, EHudPriority::InfectionCountdown,
        "<span color='#FF4555'>%s<br>%s</span>", title.c_str(), playerLine.c_str());
}

// make players who've been picked as MZ recently less likely to be picked again
// store a variable in ZEPlayer, which gets initialized with value 100 if they are picked to be a mother zombie
// the value represents a % chance of the player being skipped next time they are picked to be a mother zombie
// If the player is skipped, next random player is picked to be mother zombie (and same skip chance logic applies to him)
// the variable gets decreased by 20 every round
void ZM_InitialInfection()
{
	if (g_ZMRoundState != EZMRoundState::ROUND_START || !GetGlobals())
		return;

	// mz infection candidates
	std::vector<CCSPlayerController*> vecCandidateControllers;
	for (int i = 0; i < GetGlobals()->maxClients; i++)
	{
		CCSPlayerController* pController = CCSPlayerController::FromSlot(i);
		if (!pController || !pController->IsConnected() || !pController->GetZEPlayer() || pController->m_iTeamNum() != CS_TEAM_CT)
			continue;

		CCSPlayerPawn* pPawn = (CCSPlayerPawn*)pController->GetPawn();
		if (!pPawn || !pPawn->IsAlive())
			continue;

		vecCandidateControllers.push_back(pController);
	}

    const int aliveCandidates = static_cast<int>(vecCandidateControllers.size());
    if (aliveCandidates < std::max(2, static_cast<int>(g_cvarZMInfectSpawnMinCountReq.Get())))
        return;
    int mode = g_queuedOutbreak;
    if (mode < 0)
    {
        mode = g_cvarZMSpecialRounds.Get() && aliveCandidates >= g_cvarZMSpecialMinPlayers.Get()
            && rand() % 100 < g_cvarZMSpecialChance.Get() ? rand() % 5 : -1;
        mode = mode < 0 ? 4 : (mode == 4 ? 5 : mode);
    }
    const bool plague = mode == 3;
    const bool swarm = mode == 5;
    int iMZToInfect = swarm ? aliveCandidates / 2 : plague ? std::clamp((3 * aliveCandidates + 5) / 10, std::min(2,aliveCandidates-1), aliveCandidates - 1) : 1;
    int motherCount = 0;
    std::string firstZombieName;
    bool vecIsMZ[MAX_PLAYERS] = {};
	// get spawn points
	std::vector<SpawnPoint*> spawns;
	if (g_cvarZMInfectSpawnType.Get() == (int)EZMSpawnType::ZM_RESPAWN)
		spawns = ZM_GetSpawns();
	if (g_cvarZMInfectSpawnType.Get() == (int)EZMSpawnType::ZM_RESPAWN && !spawns.size())
	{
		ClientPrintAll(HUD_PRINTTALK, ZM_PREFIX "There are no spawns!");
		return;
	}

	// Roll one special round before classic 1/2/3 mother selection.
	// These class entries are hidden from manual player selection.
    const uint64 requestedTarget = g_queuedTarget;
    g_queuedOutbreak = -1;
    g_queuedTarget = 0;
    if (mode >= 0 && mode < 3)
    {
        const int roll = mode;
		const char* specialClass = roll == 0 ? "DemonSpecial" :
			(roll == 1 ? "NemesisSpecial" : "GhoulSpecial");
		auto special = g_pZRPlayerClassManager->GetZombieClass(specialClass);
		if (special && special->bEnabled)
		{
			auto* chosen = vecCandidateControllers[rand() % aliveCandidates];
			if (requestedTarget)
                for (auto* candidate : vecCandidateControllers)
                    if (auto* ze = candidate->GetZEPlayer(); ze && ze->GetSteamId() && ze->GetSteamId64() == requestedTarget)
                        chosen = candidate;
            ZM_InfectMotherZombie(chosen, spawns, false);
			auto* pawn = chosen->GetPlayerPawn();
			if (pawn)
			{
				g_pZRPlayerClassManager->ApplyZombieClass(special, pawn);
				g_ZMSpecialController = chosen->GetHandle();
				g_ZMSpecialRound = roll == 0 ? ZMSpecialRound::DEMON :
					(roll == 1 ? ZMSpecialRound::NEMESIS : ZMSpecialRound::GHOUL);
				g_bRespawnEnabled = false;
                pawn->m_clrRender = Color(255,65,65,255);
				g_ZMRoundState = EZMRoundState::POST_INFECTION;
                if (roll == 0)
				{
					ClientPrintAll(HUD_PRINTTALK, ZM_PREFIX "DEMON IS UNLEASHED! Survive the Marauder.");
					ZM_NightfallAnnounceOutbreak("DEMON IS UNLEASHED! RUN!",
						chosen->GetPlayerName(), "IS THE DEMON");
				}
				else if (roll == 1)
				{
					ClientPrintAll(HUD_PRINTTALK, ZM_PREFIX "NEMESIS IS UNLEASHED! It kills instead of infecting.");
					ZM_NightfallAnnounceOutbreak("NEMESIS IS COMING!",
						chosen->GetPlayerName(), "IS THE NEMESIS");
				}
				else
				{
					ClientPrintAll(HUD_PRINTTALK, ZM_PREFIX "GHOUL INFECTION! One Ghoul can spread the infection.");
					ZM_NightfallAnnounceOutbreak("GHOUL INFECTION! RUN!",
						chosen->GetPlayerName(), "IS THE GHOUL");
				}
				g_NightfallInfectionRemaining = 0;
				g_ZMRoundState = EZMRoundState::POST_INFECTION;
				ZMMS_StartStatusHud();
				return;
			}
		}
	}
	// infect
	int iFailSafeCounter = 0;
	while (iMZToInfect > 0)
	{
		// If we somehow don't have enough mother zombies after going through the players 5 times,
		if (iFailSafeCounter >= 5)
		{
			for (int i = 0; i < vecCandidateControllers.size(); i++)
			{
				// at 5, reset everyone's immunity but mother zombies from this and last round
				// at 6, reset everyone's immunity but mother zombies from this round
				ZEPlayer* pPlayer = vecCandidateControllers[i]->GetZEPlayer();
				if (pPlayer->GetImmunity() < 100 || (iFailSafeCounter >= 6 && !vecIsMZ[pPlayer->GetPlayerSlot().Get()]))
					pPlayer->SetImmunity(0);
			}
		}

		// a list of player who survived the previous mz roll of this round
		std::vector<CCSPlayerController*> vecSurvivorControllers;
		for (CCSPlayerController* pController : vecCandidateControllers)
		{
			// don't even bother with picked mz or player with 100 immunity
			ZEPlayer* pPlayer = pController->GetZEPlayer();
			if (pPlayer && !vecIsMZ[pPlayer->GetPlayerSlot().Get()] && pPlayer->GetImmunity() < 100)
				vecSurvivorControllers.push_back(pController);
		}

		// no enough human even after triggering fail safe
		if (iFailSafeCounter >= 6 && vecSurvivorControllers.size() == 0)
			break;

		while (vecSurvivorControllers.size() > 0 && iMZToInfect > 0)
		{
			int randomindex = rand() % vecSurvivorControllers.size();

			CCSPlayerController* pController = (CCSPlayerController*)vecSurvivorControllers[randomindex];
			CCSPlayerPawn* pPawn = (CCSPlayerPawn*)pController->GetPawn();
			ZEPlayer* pPlayer = vecSurvivorControllers[randomindex]->GetZEPlayer();
			// roll for immunity
			if (rand() % 100 < pPlayer->GetImmunity())
			{
				vecSurvivorControllers.erase(vecSurvivorControllers.begin() + randomindex);
				continue;
			}

			// Never pick the same candidate twice in this outbreak.
			vecSurvivorControllers.erase(vecSurvivorControllers.begin() + randomindex);
			if (motherCount == 0)
				firstZombieName = ZM_NightfallCleanName(pController->GetPlayerName());
			ZM_InfectMotherZombie(pController, spawns, motherCount++ == 0);
			pPlayer->SetImmunity(100);
			vecIsMZ[pPlayer->GetPlayerSlot().Get()] = true;

			iMZToInfect--;
		}
		iFailSafeCounter++;
	}

	// reduce everyone's immunity except mz
	for (int i = 0; i < GetGlobals()->maxClients; i++)
	{
		ZEPlayer* pPlayer = g_playerManager->GetPlayer(i);
		if (!pPlayer || vecIsMZ[i])
			continue;

		pPlayer->SetImmunity(pPlayer->GetImmunity() - g_cvarZMMZImmunityReduction.Get());
	}

	if (g_cvarZMRespawnDelay.Get() < 0.0f)
		g_bRespawnEnabled = false;

	// Announce the actual first infected player, not a generic Mother Zombie skin.
	g_NightfallInfectionRemaining = 0;
	g_ZMRoundState = EZMRoundState::POST_INFECTION;
	if (swarm) { g_ZMSpecialRound = ZMSpecialRound::SWARM; g_bRespawnEnabled=false; }
	if (motherCount > 0)
		ZM_NightfallAnnounceOutbreak(swarm ? "SWARM INFECTION HAS STARTED!" : plague ? "MULTIPLE INFECTION HAS STARTED!" : "INFECTION HAS STARTED!!!",
			(swarm || plague) ? nullptr : firstZombieName.c_str(), "IS THE FIRST ZOMBIE");
    // Play eight-second segments of the supplied 3-minute fight track.
    // Round-scoped timers stop re-triggering on round end or map change.
    if(g_cvarZMUserFightMusic.Get() && g_cvarZMUserAudio.Get() && g_cvarZMNightfallWorkshop.Get())
    {
        CTimer::Create(0.4f,TIMERFLAG_MAP|TIMERFLAG_ROUND,[](){
            if(g_ZMRoundState!=EZMRoundState::POST_INFECTION)return -1.f;
            ZM_UserAudioAll("zmms.audio.round.fight");
            return 8.4f;
        });
    }
	ZMMS_StartStatusHud();
}

void ZM_StartInitialCountdown()
{
	if (g_cvarZMInfectSpawnTimeMin.Get() > g_cvarZMInfectSpawnTimeMax.Get())
		g_cvarZMInfectSpawnTimeMin.Set(g_cvarZMInfectSpawnTimeMax.Get());

	int iRand = rand();
	auto iSecondsElapsed = std::make_shared<int>(0);
	CTimer::Create(0.0f, TIMERFLAG_MAP | TIMERFLAG_ROUND, [iRand, iSecondsElapsed]() {
		if (g_ZMRoundState != EZMRoundState::ROUND_START)
			return -1.0f;

		int g_iInfectionCountDown = g_cvarZMInfectSpawnTimeMin.Get() + (iRand % (g_cvarZMInfectSpawnTimeMax.Get() - g_cvarZMInfectSpawnTimeMin.Get() + 1));
		g_iInfectionCountDown -= *iSecondsElapsed;
		g_NightfallInfectionRemaining = std::max(0, g_iInfectionCountDown);
        g_NightfallLastStatusTick = -1;
        if (g_iInfectionCountDown > 0) ZM_NightfallPushHud();
        // Ten separate voice clips from countdown.zip; play exactly once
        // as each native countdown tick lands. 8-bit originals are normalized
        // into PCM16/44.1 kHz in the Workshop source package.
        if(g_iInfectionCountDown>=1 && g_iInfectionCountDown<=10)
        {
            const std::string sound=std::string("nightfall.round.countdown_")+
                (g_iInfectionCountDown<10?"0":"")+std::to_string(g_iInfectionCountDown);
            ZM_UserAudioAll(sound.c_str());
        }

		if (g_iInfectionCountDown <= 0)
		{
			ZM_InitialInfection();
            if (g_ZMRoundState == EZMRoundState::ROUND_START)
            {
                *iSecondsElapsed = 0;
                return 1.f;
            }
            return -1.0f;
		}

		if (g_cvarZMInfectCountdown.Get() && !ZM_NightfallReady() && g_iInfectionCountDown <= 60)
		{
			// Match the clean orange center text shown in the reference video.
			SendHudMessageAll(1, EHudPriority::InfectionCountdown,
				"<span color='#FF8000'>INFECTION IN %is</span>", g_iInfectionCountDown);
		}
		(*iSecondsElapsed)++;

		return 1.0f;
	});
}

bool ZM_Hook_OnTakeDamage_Alive(CTakeDamageInfo* pInfo, CCSPlayerPawn* pVictimPawn, bool bNotAlive)
{
	CCSPlayerPawn* pAttackerPawn = (CCSPlayerPawn*)pInfo->m_hAttacker.Get();

	if (!(pAttackerPawn && pVictimPawn && pAttackerPawn->IsPawn() && pVictimPawn->IsPawn()))
		return false;
	
	CCSPlayerController* pAttackerController = CCSPlayerController::FromPawn(pAttackerPawn);
	CCSPlayerController* pVictimController = CCSPlayerController::FromPawn(pVictimPawn);
    if (!pVictimController || !pAttackerController) return false;

	if (bNotAlive)
	{
		const char* pszAbilityClass = pInfo->m_hAbility.Get() ? pInfo->m_hAbility.Get()->GetClassname() : "";
		if (pAttackerPawn->m_iTeamNum() == CS_TEAM_T && pVictimPawn->m_iTeamNum() == CS_TEAM_CT && !V_strncmp(pszAbilityClass, "weapon_knife", 12))
		{
			if (g_ZMSpecialRound == ZMSpecialRound::SWARM) return false;
			// Demon and Nemesis are lethal boss rounds, not infections.
			if ((g_ZMSpecialRound == ZMSpecialRound::DEMON ||
			     g_ZMSpecialRound == ZMSpecialRound::NEMESIS) &&
			    pAttackerController && g_ZMSpecialController.Get() == pAttackerController)
			{
				pInfo->m_flDamage = std::max(pInfo->m_flDamage,
					static_cast<float>(pVictimPawn->m_iHealth() + 2000));
				return false; // let the game register the actual knife death
			}
			char msg[256];

			int times = 1;
			ZEPlayer* pPlayer = pVictimController->GetZEPlayer();
			if (pPlayer)
			{
				std::shared_ptr<ZRClass> activeClass = pPlayer->GetActiveZRClass();

				if (activeClass && activeClass->iTeam == CS_TEAM_CT)
					times = static_pointer_cast<ZRHumanClass>(activeClass)->iArmor;

				if (times > 1) // If armor is set.
				{
					int hits = pPlayer->GetHitsFromZombies();
					hits++;
					pPlayer->SetHitsFromZombies(hits);
					if (hits >= times)
					{
						// If hit more times than the armour then zombify
						ZM_Infect(pAttackerController, pVictimController, false);
					}
					return true; // nullify the damage
				}
			}

			ZM_Infect(pAttackerController, pVictimController, false);
			return true; // nullify the damage
		}
		return false;
	}
	else
	{
		if (g_cvarZMGroanChance.Get() && pVictimPawn->m_iTeamNum() == CS_TEAM_T && (rand() % g_cvarZMGroanChance.Get()) == 1)
			pVictimPawn->EmitSound("zr.amb.zombie_pain");

		// grenade and molotov knockback
		if (pAttackerPawn->m_iTeamNum() == CS_TEAM_CT && pVictimPawn->m_iTeamNum() == CS_TEAM_T)
		{
			CEntityInstance* pInflictor = pInfo->m_hInflictor.Get();
			const char* pszInflictorClass = pInflictor ? pInflictor->GetClassname() : "";
			// inflictor class from grenade damage is actually hegrenade_projectile
			bool bGrenade = V_strncmp(pszInflictorClass, "hegrenade", 9) == 0;
			bool bInferno = V_strncmp(pszInflictorClass, "inferno", 7) == 0;

			if (g_cvarZMNapalmGrenades.Get() && bGrenade)
			{
				// Scale burn duration by damage, so nades from farther away burn zombies for less time
				float flDuration = (pInfo->m_flDamage / g_cvarZMNapalmFullDamage.Get()) * g_cvarZMNapalmDuration.Get();
				flDuration = clamp(flDuration, 0.0f, g_cvarZMNapalmDuration.Get());

				// Can't use the same inflictor here as it'll end up calling this again each burn damage tick
				// DMG_BURN makes loud noises so use DMG_FALL instead which is completely silent
				IgnitePawn(pVictimPawn, flDuration, pAttackerPawn, pAttackerPawn, nullptr, DMG_FALL);
			}

            // Grenade/Molotov fire remains the real CS2 inferno, with a short
            // extra amber burst at its first impact on each zombie.
            if (g_cvarZMNapalmFX.Get() && (bInferno || (bGrenade && g_cvarZMNapalmGrenades.Get())) &&
                pVictimController)
            {
                const int victimSlot=pVictimController->GetPlayerSlot();
                if(victimSlot>=0 && victimSlot<MAX_PLAYERS &&
                   (g_ZMNapalmVisualAt[victimSlot]==0.f ||
                    g_flUniversalTime-g_ZMNapalmVisualAt[victimSlot]>=3.f))
                {
                    g_ZMNapalmVisualAt[victimSlot]=g_flUniversalTime;
                    auto where=pVictimPawn->GetAbsOrigin();
                    ZM_DrawNapalmImpact(Vector(where.x,where.y,where.z+36.f));
                    if(g_flUniversalTime-g_ZMNapalmLastAudioAt>=3.5f)
                    {
                        g_ZMNapalmLastAudioAt=g_flUniversalTime;
                        ZM_UserAudioAll("zmms.fx.napalm.ignite");
                    }
                }
            }
			if (bGrenade || bInferno)
				ZM_ApplyKnockbackExplosion((CBaseEntity*)pInflictor, (CCSPlayerPawn*)pVictimPawn, (int)pInfo->m_flDamage, bInferno);
		}
		return false;
	}
}

// can prevent purchasing and picking it up
AcquireResult ZM_Detour_CCSPlayer_ItemServices_CanAcquire(CCSPlayer_ItemServices* pItemServices, CEconItemView* pEconItem)
{
	CCSPlayerPawn* pPawn = pItemServices->GetPawn();

	if (!pPawn)
		return AcquireResult::Allowed;

	const WeaponInfo_t* pWeaponInfo = FindWeaponInfoByItemDefIndex(pEconItem->m_iItemDefinitionIndex);

	if (!pWeaponInfo)
		return AcquireResult::Allowed;

	if (pPawn->m_iTeamNum() == CS_TEAM_T && !CCSPlayer_ItemServices::IsAwsProcessing() && V_strncmp(pWeaponInfo->m_pClass, "weapon_knife", 12) && V_strncmp(pWeaponInfo->m_pClass, "weapon_c4", 9))
		return AcquireResult::NotAllowedByTeam;
	if (pPawn->m_iTeamNum() == CS_TEAM_CT && !g_pZRWeaponConfig->FindWeapon(pWeaponInfo->m_pClass))
		return AcquireResult::NotAllowedByProhibition;

	// doesn't guarantee the player will acquire the weapon, it just allows the original function to run
	return AcquireResult::Allowed;
}

bool ZM_Detour_CEntityIdentity_AcceptInput(CEntityIdentity* pThis, CUtlSymbolLarge* pInputName, CEntityInstance* pActivator, CEntityInstance* pCaller, variant_t* value)
{
	const char* inputName = pInputName->String();

	if (!V_strcasecmp(pThis->GetClassname(), "info_map_parameters") && !V_strcasecmp(inputName, "FireWinCondition"))
	{
		switch (value->Get<int>())
		{
			case CSRoundEndReason::TargetBombed:
			case CSRoundEndReason::VIPKilled:
			case CSRoundEndReason::TerroristsEscaped:
			case CSRoundEndReason::TerroristWin:
			case CSRoundEndReason::HostagesNotRescued:
			case CSRoundEndReason::VIPNotEscaped:
			case CSRoundEndReason::CTSurrender:
			case CSRoundEndReason::TerroristsPlanted:
				ZM_FinishRound(CS_TEAM_T);
				return true;
			case CSRoundEndReason::VIPEscaped:
			case CSRoundEndReason::CTStoppedEscape:
			case CSRoundEndReason::TerroristsStopped:
			case CSRoundEndReason::BombDefused:
			case CSRoundEndReason::CTWin:
			case CSRoundEndReason::HostagesRescued:
			case CSRoundEndReason::TargetSaved:
			case CSRoundEndReason::TerroristsNotEscaped:
			case CSRoundEndReason::TerroristsSurrender:
			case CSRoundEndReason::CTsReachedHostage:
				ZM_FinishRound(CS_TEAM_CT);
				return true;
			// This would allow maps to mess with timeleft, so we're actually just going to block it entirely
			case CSRoundEndReason::GameStart:
				return false;
			case CSRoundEndReason::Draw:
			default:
				ZM_FinishRound(CS_TEAM_NONE);
				return true;
		}
	}

	if (!g_hRespawnToggler.IsValid())
		return true;

	CBaseEntity* relay = g_hRespawnToggler.Get();

	// Must be an input into our zr_toggle_respawn relay
	if (!relay || pThis != relay->m_pEntity)
		return true;

	if (!V_strcasecmp(inputName, "Trigger"))
		ZM_ToggleRespawn();
	else if (!V_strcasecmp(inputName, "Enable") && !g_bRespawnEnabled)
		ZM_ToggleRespawn(true, true);
	else if (!V_strcasecmp(inputName, "Disable") && g_bRespawnEnabled)
		ZM_ToggleRespawn(true, false);
	else
		return true;

	ClientPrintAll(HUD_PRINTTALK, ZM_PREFIX "Respawning is %s!", g_bRespawnEnabled ? "enabled" : "disabled");
	return true;
}

void ZM_SpawnPlayer(CCSPlayerController* pController)
{
    if (!pController || !pController->IsConnected())
        return;

    if (g_ZMRoundState == EZMRoundState::POST_INFECTION && !g_bRespawnEnabled) return;
    // Original ZombieMod autojoin: humans play CT until mother zombies spawn.
    pController->ChangeTeam(g_ZMRoundState == EZMRoundState::POST_INFECTION ? CS_TEAM_T : CS_TEAM_CT);

    // End the empty initial round, but do NOT exit before scheduling a spawn.
    // On the older code this early return could leave the first player in limbo.
    if (!ZM_IsTeamAlive(CS_TEAM_CT) && !ZM_IsTeamAlive(CS_TEAM_T) && g_ZMRoundState != EZMRoundState::ROUND_END && g_pGameRules)
    {
        g_pGameRules->TerminateRound(1.0f, CSRoundEndReason::GameStart);
        g_ZMRoundState = EZMRoundState::ROUND_END;
    }

    CHandle<CCSPlayerController> handle = pController->GetHandle();
    // Survive a forced first-round restart, but never survive a map transition.
    CTimer::Create(2.0f, TIMERFLAG_MAP, [handle]() {
        CCSPlayerController* pJoiningController = handle.Get();
        if (!pJoiningController || !pJoiningController->IsConnected() ||
            !g_bRespawnEnabled || pJoiningController->m_iTeamNum < CS_TEAM_T)
            return -1.0f;

        CCSPlayerPawn* pPawn = pJoiningController->GetPlayerPawn();
        if (!pPawn || !pPawn->IsAlive())
            pJoiningController->Respawn();
        return -1.0f;
    });
}

void ZM_Hook_ClientPutInServer(CPlayerSlot slot, char const* pszName, int type, uint64 xuid)
{
	CCSPlayerController* pController = CCSPlayerController::FromSlot(slot);
	if (!pController)
		return;

	// Running ChangeTeam()/TerminateRound() inside ClientPutInServer can
	// re-enter the signon and player-spawn code before the client is ready.
	// Defer gameplay initialization until after this engine callback returns.
	ZMMS_ResetClient(slot.Get());
	ZM_NightfallOnClientJoin(slot.Get());
	CHandle<CCSPlayerController> hController = pController->GetHandle();
	CTimer::Create(0.75f, TIMERFLAG_MAP, [hController]() {
		CCSPlayerController* pJoiningController = hController.Get();
		if (!pJoiningController || !pJoiningController->IsConnected() || !g_cvarZMEnable.Get())
			return -1.0f;

		Message("[ZM.MS] Deferred ZombieMod join: starting gameplay initialization\n");
		ZEPlayer* pPlayer = pJoiningController->GetZEPlayer();
		if (pPlayer)
		{
			pPlayer->SetHitsFromZombies(0);
			pPlayer->SetHumanTeleUsages(0);
			pPlayer->SetZombieTeleUsages(0);
			pPlayer->SetFrozen(false);
		}

		Message("[ZM.MS] Deferred ZombieMod join: requesting team and spawn\n");
		ZM_SpawnPlayer(pJoiningController);
		Message("[ZM.MS] Deferred ZombieMod join: completed\n");
		return -1.0f;
	});
}

void ZM_Hook_ClientCommand_JoinTeam(CPlayerSlot slot, const CCommand& args)
{
	CCSPlayerController* pController = CCSPlayerController::FromSlot(slot);
	if (!pController)
		return;

	CCSPlayerPawn* pPawn = (CCSPlayerPawn*)pController->GetPawn();
	if (pPawn && pPawn->IsAlive())
		pPawn->CommitSuicide(false, true);

	if (args.ArgC() >= 2 && !V_strcmp(args.Arg(1), "1"))
		pController->SwitchTeam(CS_TEAM_SPECTATOR);
	else if (pController->m_iTeamNum == CS_TEAM_SPECTATOR)
		ZM_SpawnPlayer(pController);
}

void ZM_OnPlayerTakeDamage(CCSPlayerPawn* pVictimPawn, const CTakeDamageInfo* pInfo, const float damage)
{
    // Hit reaction differs from actual weapon recoil. We reset only bullet
    // impact punch after the engine applies damage. No health is suppressed.
    if(pInfo && pVictimPawn && pVictimPawn->IsAlive() &&
       (pInfo->m_bitsDamageType & DMG_BULLET) && g_cvarZMNoDamagePunch.Get())
    {
        const CHandle<CCSPlayerPawn> victim=pVictimPawn->GetHandle();
        CTimer::Create(0.f,TIMERFLAG_MAP|TIMERFLAG_ROUND,[victim](){
            auto* pawn=victim.Get();
            if(pawn && pawn->IsAlive())
            {
                auto* punch=pawn->m_pAimPunchServices();
                if(punch)
                {
                    punch->m_unpredictableBaseAngle()=QAngle(0.f,0.f,0.f);
                    punch->m_predictableBaseAngle()=QAngle(0.f,0.f,0.f);
                    punch->m_predictableBaseAngleVel()=QAngle(0.f,0.f,0.f);
                }
            }
            return -1.f;
        });
    }
	// bullet & knife only
	if ((!(pInfo->m_bitsDamageType & DMG_BULLET) && !(pInfo->m_bitsDamageType & DMG_SLASH)) || !pInfo->m_pTrace || !pInfo->m_pTrace->m_pHitbox)
		return;

	const auto pVictimController = reinterpret_cast<CCSPlayerController*>(pVictimPawn->GetController());
	if (!pVictimController || !pVictimController->IsConnected())
		return;

	if (!pInfo->m_AttackerInfo.m_bIsPawn)
		return;

	const auto pKillerPawn = pInfo->m_AttackerInfo.m_hAttackerPawn.Get();
	if (!pKillerPawn || !pKillerPawn->IsPawn()) // I don't know why this maybe non-pawn entity??
		return;

	const auto pAbility = pInfo->m_hAbility.Get();
	if (!pAbility)
		return;

	const char* pszWeapon = pAbility->GetClassname();

	if (!V_strncasecmp(pszWeapon, "weapon_", 7))
		pszWeapon = reinterpret_cast<CBasePlayerWeapon*>(pAbility)->GetWeaponClassname();

	if (pKillerPawn->m_iTeamNum() == CS_TEAM_CT && pVictimPawn->m_iTeamNum() == CS_TEAM_T)
	{
		auto flClassKnockback = 1.0f;
		float flCashScale = g_cvarZMDamageCashScale.Get();

		// Use independent V4 damage economy default when the legacy CS2Fixes cfg sets 0.
		const auto pKillerController = pKillerPawn->GetOriginalController();
		ZMMS_RewardHumanDamage(pKillerController,damage,flCashScale);
		ZM_NightfallZombieHit(pKillerController, pVictimPawn, std::max(1,static_cast<int>(damage)));

		if (pVictimController->GetZEPlayer())
		{
			std::shared_ptr<ZRClass> activeClass = pVictimController->GetZEPlayer()->GetActiveZRClass();

			if (activeClass && activeClass->iTeam == CS_TEAM_T)
				flClassKnockback = static_pointer_cast<ZRZombieClass>(activeClass)->flKnockback;
		}

		ZM_ApplyKnockback(pKillerPawn, pVictimPawn, damage, pszWeapon, pInfo->m_pTrace->m_pHitbox->m_nGroupId, flClassKnockback);
	}
}

void ZM_OnPlayerDeath(IGameEvent* pEvent)
{
	// fake player_death, don't need to respawn or check win condition
	if (pEvent->GetBool("infected"))
		return;

	CCSPlayerController* pVictimController = (CCSPlayerController*)pEvent->GetPlayerController("userid");
	if (!pVictimController)
		return;
	CCSPlayerPawn* pVictimPawn = (CCSPlayerPawn*)pVictimController->GetPawn();
	if (!pVictimPawn)
		return;

	ZMMS_RewardKill(pEvent);
    if(pVictimPawn->m_iTeamNum()==CS_TEAM_T && g_ZMRoundState==EZMRoundState::POST_INFECTION){
        CTimer::Create(0.f,TIMERFLAG_MAP|TIMERFLAG_ROUND,[](){
            if(g_ZMRoundState==EZMRoundState::POST_INFECTION) ZM_CheckTeamWinConditions(CS_TEAM_CT);
            return -1.f;
        });
    }
    ZM_CheckTeamWinConditions(pVictimPawn->m_iTeamNum() == CS_TEAM_T ? CS_TEAM_CT : CS_TEAM_T);

	if (pVictimPawn->m_iTeamNum() == CS_TEAM_T && g_ZMRoundState == EZMRoundState::POST_INFECTION)
		pVictimPawn->EmitSound("zr.amb.zombie_die");

	// respawn player
	CHandle<CCSPlayerController> handle = pVictimController->GetHandle();
	CTimer::Create(g_cvarZMRespawnDelay.Get() < 0.0f ? 2.0f : g_cvarZMRespawnDelay.Get(), TIMERFLAG_MAP | TIMERFLAG_ROUND, [handle]() {
		CCSPlayerController* pController = (CCSPlayerController*)handle.Get();
		if (!pController || g_ZMRoundState == EZMRoundState::ROUND_END || !g_bRespawnEnabled || pController->m_iTeamNum < CS_TEAM_T)
			return -1.0f;
		pController->Respawn();
		return -1.0f;
	});
}

void ZM_OnRoundFreezeEnd(IGameEvent* pEvent)
{
	g_safe = true;
    ZM_NightfallPushHud();
    if (!ZM_NightfallReady())
        SendHudMessageAll(5, EHudPriority::InfectionCountdown, "<span color='#78DC75'>SAFE NOW - THE VIRUS HAS NOT SPREAD YET</span>");
    CTimer::Create(5.f, TIMERFLAG_MAP | TIMERFLAG_ROUND, []() {
        g_safe = false;
        if (g_ZMRoundState == EZMRoundState::ROUND_START) ZM_StartInitialCountdown();
        return -1.f;
    });
}

// there is probably a better way to check when time is running out...
void ZM_OnRoundTimeWarning(IGameEvent* pEvent)
{
	CTimer::Create(10.0, TIMERFLAG_MAP | TIMERFLAG_ROUND, []() {
		if (g_ZMRoundState == EZMRoundState::ROUND_END)
			return -1.0f;
		// Humans win at the clock if even one survivor remains; otherwise zombies.
		ZM_EndRound(ZM_IsTeamAlive(CS_TEAM_CT) ? CS_TEAM_CT : CS_TEAM_T);
		return -1.0f;
	});
}

// check whether players on a team are all dead
bool ZM_IsTeamAlive(int iTeamNum)
{
	CCSPlayerPawn* pPawn = nullptr;
	while (nullptr != (pPawn = (CCSPlayerPawn*)UTIL_FindEntityByClassname(pPawn, "player")))
	{
		if (!pPawn->IsAlive())
			continue;

		if (pPawn->m_iTeamNum() == iTeamNum)
			return true;
	}
	return false;
}

// check whether a team has won the round, if so, end the round and incre score
bool ZM_CheckTeamWinConditions(int iTeamNum)
{
	if (g_ZMRoundState == EZMRoundState::ROUND_END || (iTeamNum == CS_TEAM_CT && (g_ZMRoundState != EZMRoundState::POST_INFECTION || !ZM_IsTeamAlive(CS_TEAM_CT))) || (iTeamNum != CS_TEAM_T && iTeamNum != CS_TEAM_CT))
		return false;

	// check the opposite team
	if (ZM_IsTeamAlive(iTeamNum == CS_TEAM_CT ? CS_TEAM_T : CS_TEAM_CT))
		return false;

	// allow the team to win
	ZM_EndRound(iTeamNum);

	return true;
}

void ZM_EndRound(int iTeamNum)
{
	bool bServerIdle = true;

	if (!GetGlobals() || !g_pGameRules)
		return;

	for (int i = 0; i < GetGlobals()->maxClients; i++)
	{
		ZEPlayer* pPlayer = g_playerManager->GetPlayer(i);

		if (g_cvarZMRunWithBots.Get())
		{
			// Don't skip any players, even bots.
			if (!pPlayer || (!(pPlayer->IsConnected() && pPlayer->IsInGame()) && !pPlayer->IsFakeClient()))
				continue;
		}
		else
		{
			// Only checks for connected real players for activity.
			if (!pPlayer || !pPlayer->IsConnected() || !pPlayer->IsInGame() || pPlayer->IsFakeClient())
				continue;
		}

		bServerIdle = false;
		break;
	}

	// Don't end rounds while the server is idling
	if (bServerIdle)
		return;

	CSRoundEndReason iReason;
	switch (iTeamNum)
	{
		case CS_TEAM_T:
			iReason = CSRoundEndReason::TerroristWin;
			break;
		case CS_TEAM_CT:
			iReason = CSRoundEndReason::CTWin;
			break;
		default:
			iReason = CSRoundEndReason::Draw;
			break;
	}

	static ConVarRefAbstract mp_round_restart_delay("mp_round_restart_delay");
	float flRestartDelay = mp_round_restart_delay.GetFloat();

	g_pGameRules->TerminateRound(flRestartDelay, iReason);
	ZM_FinishRound(iTeamNum);
}

void ZM_FinishRound(int iTeamNum)
{
	if (g_ZMRoundState == EZMRoundState::ROUND_END)
		return;
	g_ZMRoundState = EZMRoundState::ROUND_END;
    ZM_NightfallCloseAll();
    ZM_ClearPaidShots();
	g_NightfallWinnerTeam = iTeamNum;
	g_NightfallWinnerUntil = g_flUniversalTime + 3.5f;
	g_NightfallInfectionRemaining = 0;
	g_NightfallLastStatusTick = -1;
	// Clear custom infection bar on round end. CS2 itself shows the winner.
    if (ZM_NightfallReady()) ZM_NightfallPushHud();
	// Bundled CS2Fixes events require no new audio package. Keep feedback
	// local to each listener instead of relying on one distant emitter.
	if (g_cvarZMRoundWinSounds.Get() && GetGlobals() && (iTeamNum == CS_TEAM_T || iTeamNum == CS_TEAM_CT))
	{
		const char* event=iTeamNum==CS_TEAM_T?"zmms.audio.win.zombies":"zmms.audio.win.humans";
		for (int slot = 0; slot < GetGlobals()->maxClients; slot++)
		{
			auto* player = CCSPlayerController::FromSlot(slot);
			if (player && player->IsConnected() && player->GetPlayerPawn() && !player->IsBot())
            {
                CSingleRecipientFilter recipient(player->GetPlayerSlot());
                player->GetPlayerPawn()->EmitSoundFilter(recipient,event);
            }
		}
	}
	ZM_ToggleRespawn(true, false);

	if (iTeamNum == CS_TEAM_CT)
	{
		if (!g_hTeamCT.Get())
		{
			Panic("Cannot find CTeam for CT!\n");
			return;
		}
		g_hTeamCT->m_iScore = g_hTeamCT->m_iScore() + 1;
		if (g_cvarZMHumanWinOverlayParticle.Get().Length() != 0)
		{
			CRecipientFilter filter;
			filter.AddAllPlayers();
			g_hTeamCT->DispatchParticle(g_cvarZMHumanWinOverlayParticle.Get().String(), &filter, PATTACH_MAIN_VIEW);
		}
	}
	else if (iTeamNum == CS_TEAM_T)
	{
		if (!g_hTeamT.Get())
		{
			Panic("Cannot find CTeam for T!\n");
			return;
		}
		g_hTeamT->m_iScore = g_hTeamT->m_iScore() + 1;
		if (g_cvarZMZombieWinOverlayParticle.Get().Length() != 0)
		{
			CRecipientFilter filter;
			filter.AddAllPlayers();
			g_hTeamT->DispatchParticle(g_cvarZMZombieWinOverlayParticle.Get().String(), &filter, PATTACH_MAIN_VIEW);
		}
	}
}

void ZM_CCSPlayer_WeaponServices_EquipWeapon(CCSPlayer_WeaponServices* pWeaponServices, CBasePlayerWeapon* pWeapon)
{
	// Reserve ammunition is per equipped firearm; leave the magazine size
	// unchanged unless the legacy infinite-magazine option is explicitly used.
	if (!pWeapon || !pWeapon->GetWeaponVData())
		return;
	const int gear = pWeapon->GetWeaponVData()->m_GearSlot();
	if (gear != GEAR_SLOT_RIFLE && gear != GEAR_SLOT_PISTOL)
		return;
	const int amount = g_cvarZMInfiniteAmmo.Get() ? g_cvarZMInfiniteAmmoTotal.Get() : g_cvarZMReserveAmmo.Get();
	if (amount <= 0)
		return;
	pWeapon->GetWeaponVData()->m_nPrimaryReserveAmmoMax() = amount;
	if (g_cvarZMInfiniteAmmo.Get())
		pWeapon->GetWeaponVData()->m_iMaxClip1() = amount;
	const std::string ammo = std::to_string(amount);
	pWeapon->AcceptInput("SetReserveAmmoAmount", ammo.c_str());
}

void ZM_PostEventAbstract_SosStartSoundEvent(const uint64* pClients, CNetMessagePB<CMsgSosStartSoundEvent>* pMsg)
{
	static uint32 screamHash;
	static std::set<uint32> soundEventHashes;

	ExecuteOnce(
		screamHash = GetSoundEventHash("zr.amb.scream");
		soundEventHashes.insert(GetSoundEventHash("zr.amb.zombie_die"));
		soundEventHashes.insert(GetSoundEventHash("zr.amb.zombie_pain"));
		soundEventHashes.insert(GetSoundEventHash("zr.amb.zombie_voice_idle")););

	// Filter out people with zsounds disabled from hearing this sound
	if (pMsg->soundevent_hash() == screamHash)
		*(uint64*)pClients &= g_playerManager->GetZSoundsInfectMask();
	else if (soundEventHashes.contains(pMsg->soundevent_hash()))
		*(uint64*)pClients &= g_playerManager->GetZSoundsMask();
}

static void ZM_DrawLaserBetween(const std::vector<Vector>& startPos,
							 const std::vector<Vector>& endPos,
							 float durationSeconds)
{
	const size_t count = std::min(startPos.size(), endPos.size());

	for (size_t i = 0; i < count; ++i)
	{
		CEntityKeyValues* pKeyValues = g_pEntitySystem->CreateEntityKeyValues(nullptr, &startPos[i]);
		pKeyValues->SetString("rendercolor", "0 255 255");
		pKeyValues->SetString("width", "3.0");
		pKeyValues->SetInt("renderamt", 255);
		pKeyValues->SetInt("HDRColorScale", 3);
		pKeyValues->SetInt("spawnflags", 1);
		CBeam* beam = g_pEntitySystem->SpawnEntityByClassname<CBeam>("env_beam", pKeyValues);
		if (!beam)
			continue;
		beam->m_clrRender() = Color(0, 255, 255);
		beam->m_fWidth() = 3.0f;
		beam->m_bTurnedOff() = false;
		beam->m_nBeamFlags() = 512;
		beam->m_vecEndPos() = *(VectorWS*)&endPos[i];


		CTimer::Create(durationSeconds, TIMERFLAG_MAP | TIMERFLAG_ROUND, [beam]() {
			if (beam)
				beam->Remove();

			return -1.0f;
		});
	}
	
}


static void ZM_DrawColoredFX(const std::vector<Vector>& begins,
                            const std::vector<Vector>& ends,
                            const char* kvColor, Color tint,
                            float width, float life)
{
    if(!g_pEntitySystem || life<=0.f)return;
    const size_t count=std::min(begins.size(),ends.size());
    for(size_t i=0;i<count;i++)
    {
        CEntityKeyValues* values=g_pEntitySystem->CreateEntityKeyValues(nullptr,&begins[i]);
        if(!values)continue;
        values->SetString("rendercolor",kvColor);
        values->SetString("width","2.5");
        values->SetInt("renderamt",220);
        values->SetInt("HDRColorScale",2);
        values->SetInt("spawnflags",1);
        CBeam* beam=g_pEntitySystem->SpawnEntityByClassname<CBeam>("env_beam",values);
        if(!beam)continue;
        beam->m_clrRender()=tint;
        beam->m_fWidth()=width;
        beam->m_bTurnedOff()=false;
        beam->m_nBeamFlags()=512;
        beam->m_vecEndPos()=*(VectorWS*)&ends[i];
        const CHandle<CBeam> beamHandle=beam->GetHandle();
        CTimer::Create(life,TIMERFLAG_MAP|TIMERFLAG_ROUND,[beamHandle](){
            if(auto* activeBeam=beamHandle.Get())activeBeam->Remove();
            return -1.f;
        });
    }
}
// Native Source 2 beams: a brief radial ice shockwave, visible on any map
// without adding unverified particle paths or custom materials.
static void ZM_DrawFrostBurst(const Vector& origin,float radius)
{
    if(!g_cvarZMFrostFX.Get())return;
    constexpr float tau=6.2831853f;
    const float r=std::min(390.f,std::max(70.f,radius));
    std::vector<Vector> a,b;
    for(int i=0;i<16;i++)
    {
        const float angle=tau*static_cast<float>(i)/16.f;
        const float cs=std::cos(angle), sn=std::sin(angle);
        a.emplace_back(origin.x+cs*10.f,origin.y+sn*10.f,origin.z+12.f);
        b.emplace_back(origin.x+cs*r,origin.y+sn*r,origin.z+18.f+(i%3)*9.f);
    }
    // A two-layer expanding snowflake silhouette; no permanent beam entities.
    for(int i=0;i<12;i++)
    {
        const float theta=tau*static_cast<float>(i)/12.f;
        const float next=tau*static_cast<float>(i+1)/12.f;
        a.emplace_back(origin.x+std::cos(theta)*r*.44f,
                       origin.y+std::sin(theta)*r*.44f,origin.z+25.f);
        b.emplace_back(origin.x+std::cos(next)*r*.44f,
                       origin.y+std::sin(next)*r*.44f,origin.z+25.f);
    }
    ZM_DrawColoredFX(a,b,"75 210 255",Color(75,210,255),2.7f,0.42f);
}
static void ZM_DrawFrozenZombieFX(const Vector& center,float duration)
{
    if(!g_cvarZMFrostFX.Get())return;
    constexpr float tau=6.2831853f;
    std::vector<Vector> a,b;
    // Eight ice pillars and a connected crystal crown.
    for(int i=0;i<8;i++)
    {
        const float th=tau*static_cast<float>(i)/8.f;
        const float tn=tau*static_cast<float>(i+1)/8.f;
        const float px=center.x+std::cos(th)*33.f;
        const float py=center.y+std::sin(th)*33.f;
        a.emplace_back(px,py,center.z+7.f);
        b.emplace_back(px,py,center.z+78.f);
        a.emplace_back(px,py,center.z+78.f);
        b.emplace_back(center.x+std::cos(tn)*33.f,
                       center.y+std::sin(tn)*33.f,center.z+78.f);
    }
    ZM_DrawColoredFX(a,b,"105 220 255",Color(105,220,255),2.2f,
                     std::min(6.f,std::max(.2f,duration)));
}
static void ZM_DrawNapalmImpact(const Vector& origin)
{
    if(!g_cvarZMNapalmFX.Get())return;
    constexpr float tau=6.2831853f;
    std::vector<Vector> a,b;
    for(int i=0;i<12;i++)
    {
        const float th=tau*static_cast<float>(i)/12.f;
        const float reach=48.f+(i%3)*10.f;
        a.emplace_back(origin.x,origin.y,origin.z-15.f);
        b.emplace_back(origin.x+std::cos(th)*reach,
                       origin.y+std::sin(th)*reach,origin.z+(i%4)*23.f);
    }
    ZM_DrawColoredFX(a,b,"255 125 45",Color(255,125,45),2.5f,0.48f);
}

void ZM_CheckFrozenPlayers()
{
	if (!g_cvarZMFreezeGrenades.Get() || g_cvarZMFreezeTime.Get() < 1 || g_cvarZMFreezeRadius.Get() < 1)
		return;

	for (int i = 0; i < GetGlobals()->maxClients; i++)
	{
		ZEPlayer* pPlayer = g_playerManager->GetPlayer(i);
		CCSPlayerController* pController = CCSPlayerController::FromSlot(i);

		// If not player, alive or zombie then ignore.
		if (!pPlayer || !pController || (!pPlayer->IsFakeClient() && !pPlayer->IsConnected()) || !pPlayer->IsInGame() || !pController->IsAlive() || pController->m_iTeamNum() != CS_TEAM_T)
			continue;

		if (pPlayer->GetFrozen())
		{
			ZM_FreezePlayer(pPlayer, pController, true);
		}
	}
}

void ZM_FreezePlayer(ZEPlayer* pPlayer, CCSPlayerController* pController, bool freeze)
{
	auto velocity = pController->m_vecAbsVelocity();
	CCSPlayerPawn* pPawn = (CCSPlayerPawn*)pController->GetPawn();
	if (!pPawn)
		return;

	if (freeze)
	{
        velocity.x = 0.f;
        velocity.y = 0.f;
        velocity.z = 0.f;

		pPawn->SetAbsVelocity(velocity);
		pPawn->m_vecAbsVelocity() = velocity;
		pPawn->m_flFriction(999999.0f);
		pPawn->SetMoveType(MoveType_t::MOVETYPE_NONE);
        // Never grant zombies invulnerability during a Frost effect.
        // Existing class armor and actual bullet damage are preserved.
	}
	else
	{
        velocity.x = 0.f;
        velocity.y = 0.f;
        velocity.z = 0.f;

		pPawn->SetAbsVelocity(velocity);
		pPawn->m_vecAbsVelocity() = velocity;
		pPawn->m_flFriction(1.0f);
		pPawn->SetMoveType(MoveType_t::MOVETYPE_WALK);
        // Do not override the victim's normal spawn or class damage state.
	}
}

void ZM_DecoyExploded(IGameEvent* pEvent)
{
	
	if (!g_cvarZMFreezeGrenades.Get() || g_cvarZMFreezeTime.Get() < 1 || g_cvarZMFreezeRadius.Get() < 1)
		return;

	float x = pEvent->GetFloat("x");
	float y = pEvent->GetFloat("y");
	float z = pEvent->GetFloat("z");

	Vector vec(x, y, z);
	SphereEntity sphereEntity(vec, g_cvarZMFreezeRadius.Get());
    ZM_DrawFrostBurst(vec,static_cast<float>(g_cvarZMFreezeRadius.Get()));
    if(g_cvarZMFrostAudio.Get())ZM_UserAudioAll("zmms.fx.frost.burst");

	if (g_cvarZMFreezeLaser.Get())
		ZM_DrawLaserBetween(sphereEntity.CircleInnerPoints(), sphereEntity.CircleOuterPoints(), g_cvarZMFreezeTime.Get());

	auto* decoy = static_cast<CBaseEntity*>(g_pEntitySystem->GetEntityInstance(pEvent->GetEntityIndex("entityid")));
	if (decoy)
		decoy->Remove();


	for (int i = 0; i < GetGlobals()->maxClients; i++)
	{
		ZEPlayer* pPlayer = g_playerManager->GetPlayer(i);
		CCSPlayerController* pController = CCSPlayerController::FromSlot(i);

		if (!pPlayer || !pController)
			continue;

		// If not player, alive or zombie then ignore.
		if ((!pPlayer->IsFakeClient() && !pPlayer->IsConnected()) || !pPlayer->IsInGame() || !pController->IsAlive() || pController->m_iTeamNum() != CS_TEAM_T)
			continue;

		auto pPawn = pController->GetPawn();
		if (!pPawn)
			continue;

		auto origin = pPawn->GetAbsOrigin();
        if(sphereEntity.CollidesWithPoint(origin))
        {
            const int slot=pController->GetPlayerSlot();
            if(slot<0 || slot>=MAX_PLAYERS)continue;
            pPlayer->SetFrozen(true);
            ZM_FreezePlayer(pPlayer,pController,true);
            ZM_DrawFrozenZombieFX(Vector(origin.x,origin.y,origin.z),
                                  g_cvarZMFreezeTime.Get());
            // Repeated freezes refresh the duration without an older timer
            // prematurely unfreezing a later grenade's target.
            const int epoch=++g_ZMFrostEpoch[slot];
            const CHandle<CCSPlayerController> target=pController->GetHandle();
            CTimer::Create(g_cvarZMFreezeTime.Get(),TIMERFLAG_MAP|TIMERFLAG_ROUND,[target,slot,epoch](){
                auto* current=target.Get();
                if(!current || !current->IsConnected() || slot<0 || slot>=MAX_PLAYERS ||
                   g_ZMFrostEpoch[slot]!=epoch || current->m_iTeamNum()!=CS_TEAM_T)return -1.f;
                if(auto* player=current->GetZEPlayer())
                {
                    player->SetFrozen(false);
                    ZM_FreezePlayer(player,current,false);
                }
                return -1.f;
            });
        }

	}
}


// ZM.MS no-Workshop, chat-based classic numbered menus.
// The selected team is rechecked for every purchase, not just when opening.
enum class EZMMenu { Closed, Human, Zombie, GunCategories, Guns, ExtraWeapons, Pistols, HumanItems, ZombieItems, ZombieClasses, Profile, Vip, Admin };
static constexpr int kNightfallPageSize = 6;
static bool ZM_IsMenuZombieClass(const std::shared_ptr<ZRClass>& cls)
{
    if (!cls || !cls->bEnabled) return false;
    const char* name = cls->szClassName.c_str();
    return V_stricmp(name, "MotherZombie") && V_stricmp(name, "DemonSpecial") &&
           V_stricmp(name, "NemesisSpecial") && V_stricmp(name, "GhoulSpecial");
}
static std::string ZM_LabelZombieClass(const std::shared_ptr<ZRClass>& cls, CCSPlayerController* p)
{
    std::string label = cls->szClassName;
    if (label == "SuperDemonVIP") label = "[VIP] SUPERDEMON";
    else if (label == "SuperDemonAdmin") label = "[ADMIN] SUPERDEMON II";
    else if (label == "SuperDemonBoss") label = "[BOSS] SUPERDEMON III";
    if (p && !cls->IsApplicableTo(p)) label += " (LOCKED)";
    return label;
}

static EZMMenu g_ZMMenu[MAX_PLAYERS] = {};
static CHandle<CCSCustomHudLayout> g_hNightfallLayout;
static int g_NightfallPage[MAX_PLAYERS] = {};
static int g_NightfallHitEpoch[MAX_PLAYERS] = {};
static int g_NightfallInfectionEpoch[MAX_PLAYERS] = {};


struct NightfallExtraWeapon_t {
    const char* name;
    const char* donorClass;
    const char* modelPath;
    int price;
    int damage;
    float interval;
    const char* sound;
};
static constexpr NightfallExtraWeapon_t g_NightfallExtraWeapons[] = {
    {"ANNABELLE","weapon_ssg08","models/weapons/weapon_annabelle/weapon_annabelle.vmdl",25,245,1.10f,"nightfall.weapon.lever"},
    {"PULSE AR2","weapon_galilar","models/weapons/weapon_ar2/weapon_ar2.vmdl",40,118,0.15f,"nightfall.weapon.ar2"},
    {"HUNTER CROSSBOW","weapon_p90","models/weapons/weapon_crossbow/weapon_crossbow.vmdl",35,525,1.35f,"nightfall.weapon.bolt"},
    {"RANGER DMR","weapon_g3sg1","models/weapons/weapon_dmr/weapon_dmr.vmdl",40,185,0.36f,"nightfall.weapon.lever"},
    {"IMPULSE PISTOL","weapon_bizon","models/weapons/weapon_ipistol/weapon_ipistol.vmdl",25,125,0.24f,"nightfall.weapon.ar2"},
    {"COMBINE MP7","weapon_mp7","models/weapons/weapon_mp7_hl/weapon_mp7_hl.vmdl",25,75,0.09f,"nightfall.weapon.combine"},
    {"LAMBDA SG556","weapon_sg556","models/weapons/weapon_sg556_custom/weapon_sg556_custom.vmdl",35,105,0.14f,"nightfall.weapon.combine"},
    {"SPAS-12","weapon_nova","models/weapons/weapon_spas12/weapon_spas12.vmdl",35,340,0.78f,"nightfall.weapon.lever"},
    {"ROCKET RPG","weapon_aug","models/weapons/weapon_rpg/weapon_rpg.vmdl",50,1000,60.00f,"nightfall.weapon.rocket"},
};
static constexpr int gunCount=sizeof(g_NightfallExtraWeapons)/sizeof(g_NightfallExtraWeapons[0]);
static CHandle<CBasePlayerWeapon> g_paidWeapon[MAX_PLAYERS][gunCount];
static float g_nextPaidShot[MAX_PLAYERS][gunCount]{};
static constexpr int magazineSize[]={6,30,1,12,12,36,30,6,1};
static int g_magazine[MAX_PLAYERS][gunCount]{};
static int g_displayAmmo[MAX_PLAYERS]{};
static CHandle<CBaseEntity> g_projectiles;
static constexpr const char* boltModel="models/weapons/weapon_crossbow/weapon_crossbow_bolt.vmdl";
static constexpr const char* rocketModel="models/weapons/weapon_rpg/rpg_rocket.vmdl";
static constexpr const char* scriptPath="maps/scripts/nightfall_ballistics.vjs";
static void ZM_PrecacheExtraWeapons(IEntityResourceManifest* m) {
    for (const auto& item:g_NightfallExtraWeapons) m->AddResource(item.modelPath);
    for (const char* path:{boltModel,rocketModel,scriptPath,"soundevents/nightfall_weapons.vsndevts"}) m->AddResource(path);
}
static CHandle<CCSCustomHudLayout> g_weaponHud;
static int g_hudGun[MAX_PLAYERS]{};
static CHandle<CCSPlayerPawn> g_hiddenWeaponList[MAX_PLAYERS];
static void RestoreWeaponList(int slot) {
    if(auto* pawn=g_hiddenWeaponList[slot].Get()) pawn->m_iHideHUD=pawn->m_iHideHUD() & ~1u;
    g_hiddenWeaponList[slot].Set(nullptr);
}
static void SetWeaponHud(CCSPlayerController* p,int gun)
{
    auto* hud=g_weaponHud.Get();
    int slot=p->GetPlayerSlot();
    auto* pawn=p->GetPlayerPawn();
    if(gun<0 || !hud || g_hiddenWeaponList[slot].Get()!=pawn) RestoreWeaponList(slot);
    if(hud && gun>=0 && pawn && !(pawn->m_iHideHUD() & 1u)){
        pawn->m_iHideHUD=pawn->m_iHideHUD() | 1u;
        g_hiddenWeaponList[slot].Set(pawn);
    }
    if(hud && gun>=0){
        int ammo=g_magazine[slot][gun];
        int value=ammo==0?-std::max(1,(int)std::ceil(g_nextPaidShot[slot][gun]-g_flUniversalTime)):ammo;
        if(g_hudGun[slot]!=gun || g_displayAmmo[slot]!=value){
            const std::string label=ammo?std::to_string(ammo)+" / "+std::to_string(magazineSize[gun]):"READY IN "+std::to_string(-value)+"s";
            hud->SetDialogVariableString("PaidAmmo"+std::to_string(gun),"paidAmmo",label,p);
            g_displayAmmo[slot]=value;
        }
    }
    if(!hud || g_hudGun[slot]==gun) return;
    int old=g_hudGun[slot];
    if(old>=0) hud->SetHasClass("PaidGun"+std::to_string(old),"equipped",false,p);
    if(gun>=0) hud->SetHasClass("PaidGun"+std::to_string(gun),"equipped",true,p);
    g_hudGun[slot]=gun;
}

static void ZM_ClearPaidShots() {
    if(auto* runtime=g_projectiles.Get()) runtime->AcceptInput("RunScriptInput","ceasefire",runtime,runtime);
}
static void StartPaidWeaponSystem()
{
    if(!g_pFullFileSystem || !g_pFullFileSystem->FileExists("maps/scripts/nightfall_ballistics.vjs_c","GAME")) return;
    auto* script=g_projectiles.Get();
    if(!script) {
        auto* kv=g_pEntitySystem->CreateEntityKeyValues();
        kv->SetString("cs_script",scriptPath);
        kv->SetString("targetname","nf_ballistics_loading");
        script=g_pEntitySystem->SpawnEntityByClassname<CBaseEntity>("point_script",kv);
        if(!script) return;
        g_projectiles.Set(script);
    }
    CTimer::Create(0.25f,TIMERFLAG_MAP|TIMERFLAG_ROUND,[tries=0]() mutable {
        auto* runtime=g_projectiles.Get();
        if(!runtime || (runtime->GetName() && !V_strcmp(runtime->GetName(),"nf_ballistics_ready"))) return -1.f;
        runtime->AcceptInput("RunScriptInput","prepare",runtime,runtime);
        return ++tries<8?0.25f:-1.f;
    });
    if(!g_weaponHud.Get() && g_pFullFileSystem->FileExists("panorama/layout/custom_game/zm_ms/paid_guns.vxml_c","GAME"))
        g_weaponHud=CCSCustomHudLayout::Create("zm_ms/paid_guns","nf_paid_weapon_hud");
    for(int slot=0;slot<MAX_PLAYERS;slot++){
        RestoreWeaponList(slot);
        if(g_weaponHud.Get()) g_weaponHud.Get()->ClearClasses(slot);
        g_hudGun[slot]=-1;
    }
    CTimer::Create(0.f,TIMERFLAG_MAP|TIMERFLAG_ROUND,[](){
        auto* runtime=g_projectiles.Get();
        if(!runtime || !GetGlobals()) return -1.f;
        for(int slot=0;slot<GetGlobals()->maxClients;slot++){
            auto* p=CCSPlayerController::FromSlot(slot);
            if(!p || !p->IsConnected()) continue;
            auto* pawn=p->GetPlayerPawn();
            auto* services=pawn?pawn->m_pWeaponServices():nullptr;
            auto* active=services?services->m_hActiveWeapon().Get():nullptr;
            int gun=-1;
            if(active && pawn->IsAlive() && pawn->m_iTeamNum()==CS_TEAM_CT){
                for(int j=0;j<gunCount;j++) if(active==g_paidWeapon[slot][j].Get()){gun=j;break;}
            }
            if(gun>=0 && !g_magazine[slot][gun] && g_flUniversalTime>=g_nextPaidShot[slot][gun])
                g_magazine[slot][gun]=magazineSize[gun];
            SetWeaponHud(p,gun);
            if(gun<0) continue;
            active->Disarm();
            if(g_ZMRoundState!=EZMRoundState::POST_INFECTION || !pawn->m_pMovementServices ||
               ZM_IsMenuOpen(slot) || g_flUniversalTime<g_nextPaidShot[slot][gun]) continue;
            auto* buttons=pawn->m_pMovementServices->m_nButtons().m_pButtonStates();
            if(!buttons || !(buttons[0]&IN_ATTACK)) continue;
            const auto& item=g_NightfallExtraWeapons[gun];
            CBaseEntity* visual=nullptr;
            if(gun==2 || gun==8){
                auto* kv=g_pEntitySystem->CreateEntityKeyValues();
                kv->SetString("model",gun==2?boltModel:rocketModel);
                kv->SetInt("solid",0);
                kv->SetVector("origin",pawn->GetEyePosition());
                visual=g_pEntitySystem->SpawnEntityByClassname<CBaseEntity>("prop_dynamic_override",kv);
                if(!visual) continue;
                if(gun==8){
                    CHandle<CBaseEntity> missile=visual->GetHandle();
                    CTimer::Create(0.03f,TIMERFLAG_MAP|TIMERFLAG_ROUND,[missile](){
                        auto* entity=missile.Get();
                        if(!entity) return -1.f;
                        if(!entity->GetName() || V_strcmp(entity->GetName(),"nf_rocket_impact")) return 0.03f;
                        entity->EmitSound("nightfall.weapon.blast");
                        ZM_DrawNapalmImpact(entity->GetAbsOrigin());
                        entity->Remove();
                        return -1.f;
                    });
                }
                // Also clean up on script failure or map round termination.
                UTIL_AddEntityIOEvent(visual,"Kill",nullptr,nullptr,variant_t(""),5.f);
            }
            const std::string input="fire"+std::to_string(gun);
            runtime->AcceptInput("RunScriptInput",input.c_str(),pawn,visual?visual:static_cast<CBaseEntity*>(active));
            pawn->EmitSound(item.sound);
            --g_magazine[slot][gun];
            const float reload=gun==2 || gun==8 ? item.interval : 2.3f;
            g_nextPaidShot[slot][gun]=g_flUniversalTime+(g_magazine[slot][gun]?item.interval:reload);
        }
        return 0.015625f;
    });
}

static float g_NightfallLastHitTime[MAX_PLAYERS] = {};

static CHandle<CCSPlayerController> g_observed[MAX_PLAYERS];
static int g_menuRole[MAX_PLAYERS] = {};
static void ZM_NightfallOnClientJoin(int slot)
{
    if(slot<0 || slot>=MAX_PLAYERS) return;
    g_observed[slot]=CHandle<CCSPlayerController>();
    g_menuRole[slot]=0;
    g_ZMMenu[slot]=EZMMenu::Closed;
    g_NightfallPage[slot]=0;
    g_ZMUnlimitedClip[slot]=false;
    g_ZMNoRecoil[slot]=false;
    g_ZMRifleChosen[slot]=false;
    g_paidMask[slot]=0;
    g_ZMPistolChosen[slot]=false;
    g_ZMAdrenalineUsed[slot]=0;
    g_ZMAdrenalineActive[slot]=false;
    g_ZMAdrenalineBaseSpeed[slot]=0.f;
    g_ZMAdrenalineExpires[slot]=0.f;
    g_NightfallHitEpoch[slot]++;
    g_NightfallInfectionEpoch[slot]++;
    for(int j=0;j<gunCount;j++) { g_paidWeapon[slot][j].Set(nullptr); g_nextPaidShot[slot][j]=0.f; }
    
}

static void ZM_AccountAction(CCSPlayerController* p, const char* action)
{
    auto* ze = p ? p->GetZEPlayer() : nullptr;
    if (!ze || !ze->IsAuthenticated() || !ze->GetSteamId()) return;
    const auto command = std::string("css_zmav_menu_bridge ") +
        std::to_string(ze->GetSteamId64()) + " " + action;
    g_pEngineServer2->ServerCommand(command.c_str());
}
int ZM_AccountRank(CCSPlayerController* p)
{
    if (!p) return 0;
    const int slot = p->GetPlayerSlot();
    return slot >= 0 && slot < MAX_PLAYERS ? g_menuRole[slot] : 0;
}
static int ZM_MenuRole(CCSPlayerController* p) { return std::min(2,ZM_AccountRank(p)); }
static int ZM_NightfallCount(EZMMenu page,CCSPlayerController* player=nullptr)
{
    switch(page)
    {
        case EZMMenu::Human: return 6 + ZM_MenuRole(player);
        case EZMMenu::Zombie: return 5 + ZM_MenuRole(player);
        case EZMMenu::GunCategories: return 2;
        case EZMMenu::Guns: return 8;
        case EZMMenu::ExtraWeapons: return gunCount;
        case EZMMenu::Pistols: return 6;
        case EZMMenu::HumanItems: return 8;
        case EZMMenu::Admin: return 7;
        case EZMMenu::Vip: return player && player->m_iTeamNum()==CS_TEAM_CT ? 4 : 2;
        case EZMMenu::ZombieItems: return 7;
        case EZMMenu::Profile: return 1;
        case EZMMenu::ZombieClasses:
        {
            std::vector<std::shared_ptr<ZRClass>> choices;
            g_pZRPlayerClassManager->GetZRClassList(CS_TEAM_T,choices,nullptr);
            int count=0;
            for(const auto& cls:choices) if(ZM_IsMenuZombieClass(cls)) count++;
            return count;
        }
        default:return 0;
    }
}
static const char* ZM_NightfallTitle(EZMMenu page)
{
    switch(page)
    {
        case EZMMenu::Human: return "MAIN MENU";
        case EZMMenu::Zombie: return "ZOMBIE MENU";
        case EZMMenu::GunCategories: return "GUNS MENU";
        case EZMMenu::Guns: return "RIFLE MENU";
        case EZMMenu::ExtraWeapons: return "EXTRA WEAPONS";
        case EZMMenu::Pistols: return "PISTOL MENU";
        case EZMMenu::HumanItems: return "HUMAN ITEMS";
        case EZMMenu::Admin: return "ADMIN MENU";
        case EZMMenu::Vip: return "VIP MENU";
        case EZMMenu::ZombieItems: return "ZOMBIE ITEMS";
        case EZMMenu::ZombieClasses: return "ZOMBIE CLASSES";
        case EZMMenu::Profile: return "PLAYER PROFILE";
        default:return "MAIN MENU";
    }
}
static std::string ZM_NightfallEntry(EZMMenu page,int index,CCSPlayerController* player)
{
    static const char* guns[]={"AK-47","M4A4","M4A1-S","AWP","P90","XM1014","MP9","NEGEV"};
    static const char* pistols[]={"DESERT EAGLE","USP-S","GLOCK","P250","FIVE-SEVEN","TEC-9"};
    static const char* human[]={"GUNS MENU","EXTRA WEAPONS","ITEMS SHOP","ZOMBIE CLASS","PLAYER PROFILE","CLOSE MENU"};
    static const char* zombie[]={"ZOMBIE ITEMS","ZOMBIE CLASS","CLASS ABILITY","PLAYER PROFILE","CLOSE MENU"};
    static const char* categories[]={"RIFLE MENU","PISTOL MENU"};
    static const char* humanItems[]={
        "UNLIMITED CLIP - $45 / 1x PER ROUND",
        "NO RECOIL - $45 / 1x PER ROUND",
        "ADRENALINE SHOT - $15 / 5x PER ROUND",
        "FROST GRENADE - $30",
        "NAPALM GRENADE - $35",
        "KEVLAR ARMOR - $20", "DOUBLE JUMP - $50 / ROUND", "FIELD DRESSING +30 HP - $12"
    };
    static const char* zombieItems[]={"FLESH REPAIR +450 - $26","MUTATION +700 - $45","RAGE SPEED - $55","BLOOD RUSH +300 - $20","BONE ARMOR +600 - $36", "REGENERATE TO CLASS HEALTH - $60", "ANTIDOTE - RETURN TO HUMAN - $75"};
    if(index<0 || index>=ZM_NightfallCount(page,player))return "";
    switch(page)
    {
        case EZMMenu::Human:return index < 6 ? human[index] : index == 6 ? "VIP MENU" : "ADMIN MENU";
        case EZMMenu::Zombie:return index < 5 ? zombie[index] : index == 5 ? "VIP MENU" : "ADMIN MENU";
        case EZMMenu::GunCategories:return categories[index];
        case EZMMenu::Guns:return guns[index];
        case EZMMenu::ExtraWeapons:
            return std::string(g_NightfallExtraWeapons[index].name)+" - $"+
                std::to_string(g_NightfallExtraWeapons[index].price)+" / "+
                std::to_string(g_NightfallExtraWeapons[index].damage)+" DMG";
        case EZMMenu::Pistols:return pistols[index];
        case EZMMenu::HumanItems:return humanItems[index];
        case EZMMenu::ZombieItems:return zombieItems[index];
        case EZMMenu::Admin:{
            static const char* modes[]={"START DEMON","START NEMESIS","START GHOUL","START MULTIPLE INFECTION","START NORMAL INFECTION","START SWARM","MANAGE PLAYERS"};
            return modes[index];
        }
        case EZMMenu::Vip:return index==0?"TOGGLE VIP MULTIJUMP":index==1?"TOGGLE SPAWN ARMOR":index==2?"VIP AUG":"VIP SG 553";
        case EZMMenu::Profile:return "RETURN TO MAIN MENU";
        case EZMMenu::ZombieClasses:
        {
            std::vector<std::shared_ptr<ZRClass>> choices;
            g_pZRPlayerClassManager->GetZRClassList(CS_TEAM_T,choices,nullptr);
            int position=0;
            for(const auto& cls:choices)
                if(ZM_IsMenuZombieClass(cls))
                    if(position++==index)
                        return ZM_LabelZombieClass(cls,player)+" / "+std::to_string(cls->iHealth)+" HP";
            return "";
        }
                default:return "";
    }
}
static void ZM_NightfallPlayMenuSound(CCSPlayerController* p,bool select=false)
{
    if(!p || !p->IsConnected() || !g_cvarZMMenuSounds.Get() || !g_cvarZMNightfallWorkshop.Get()) return;
    auto* pawn=p->GetPlayerPawn();
    if (pawn && pawn->IsAlive())
    {
        CSingleRecipientFilter recipient(p->GetPlayerSlot());
        pawn->EmitSoundFilter(recipient, select ? "zmms.ui.select" : "zmms.ui.nav");
    }
}
static bool ZM_NightfallReady() { return g_cvarZMNightfallWorkshop.Get() && g_hNightfallLayout.Get() != nullptr; }
static void ZM_NightfallRefresh(CCSPlayerController* p)
{
    if(!p || !ZM_NightfallReady())return;
    const int slot=p->GetPlayerSlot();
    if(slot<0 || slot>=MAX_PLAYERS) return;
    auto* ui=g_hNightfallLayout.Get();
    const EZMMenu page=g_ZMMenu[slot];
    const bool opened=page!=EZMMenu::Closed;
    ui->SetHasClass("MenuRoot","opened",opened,p);
    // V5.7: page classes let the same six Workshop buttons use correct submenu icons.
    const EZMMenu pageForStyle=g_ZMMenu[slot];
    const EZMMenu pageTypes[]={EZMMenu::Human,EZMMenu::Zombie,EZMMenu::GunCategories,EZMMenu::Guns,EZMMenu::ExtraWeapons,EZMMenu::Pistols,EZMMenu::HumanItems,EZMMenu::ZombieItems,EZMMenu::ZombieClasses,EZMMenu::Profile};
    const char* styleNames[]={"view-human","view-zombie","view-categories","view-rifles","view-extra","view-pistols","view-human-items","view-zombie-items","view-classes","view-profile"};
    for(int j=0;j<10;j++)ui->SetHasClass("MenuRoot",styleNames[j],pageForStyle==pageTypes[j],p);
    ui->SetHasClass("NightfallScreen","menu-open",opened,p);
    ui->SetHasClass("MenuHintRoot","visible",!opened,p);
    ui->SetInputCaptureEnabled(opened,p);
    if(!opened)return;
    const int count=ZM_NightfallCount(page,p);
    const int pages=std::max(1,(count+kNightfallPageSize-1)/kNightfallPageSize);
    const int current=std::clamp(g_NightfallPage[slot],0,pages-1);
    g_NightfallPage[slot]=current;
    ui->SetHasClass("MenuRoot","nf-second-page",current==1,p);
    ui->SetHasClass("MenuRoot","view-vip",page==EZMMenu::Vip,p);
    ui->SetDialogVariableString("PageTitle","pageTitle",ZM_NightfallTitle(page),p);
    ui->SetDialogVariableString("PageIndicator","pageIndicator",
        "PAGE "+std::to_string(current+1)+" / "+std::to_string(pages),p);
    ui->SetHasClass("BtnPagePrev","disabled",current==0,p);
    ui->SetHasClass("BtnPageNext","disabled",current+1>=pages,p);
    const bool rifleLocked=page==EZMMenu::Guns && g_ZMRifleChosen[slot];
    const bool pistolLocked=page==EZMMenu::Pistols && g_ZMPistolChosen[slot];
    ui->SetDialogVariableString("PageSubtitle","pageSubtitle",
        rifleLocked?"RIFLE ALREADY SELECTED THIS ROUND":
        pistolLocked?"PISTOL ALREADY SELECTED THIS ROUND":
        (page==EZMMenu::Human || page==EZMMenu::Zombie)?"SELECT A CATEGORY":
        page==EZMMenu::Profile?"RANK SYSTEM IN DEVELOPMENT":"SELECT AN OPTION",p);
    // Profile fields use native flags and stored preferences, not invented XP.
    ui->SetDialogVariableString("ProfileName","profileName",p->GetPlayerName(),p);
    std::string rank="UNRANKED";
    if(auto* ze=p->GetZEPlayer())
    {
        if(ze->IsAdminFlagSet(ADMFLAG_ROOT))rank="OWNER";
        else if(ze->IsAdminFlagSet(ADMFLAG_GENERIC))rank="ADMIN";
        else if(ze->IsAdminFlagSet(ADMFLAG_CUSTOM1))rank="VIP";
    }
    ui->SetDialogVariableString("ProfileRank","profileRank",rank,p);
    std::string firstSeen="NOT RECORDED";
    int played=0;
    if(g_pUserPreferencesSystem && p->GetZEPlayer() && p->GetZEPlayer()->IsAuthenticated())
    {
        const char* stored=g_pUserPreferencesSystem->GetPreference(slot,"zmms_profile_first_seen","");
        if(!stored || !*stored)
        {
            const std::time_t now=std::time(nullptr);
            const std::tm* tm=std::gmtime(&now);
            char date[32]="";
            if(tm)std::strftime(date,sizeof(date),"%Y-%m-%d",tm);
            if(*date)
            {
                g_pUserPreferencesSystem->SetPreference(slot,"zmms_profile_first_seen",date);
                firstSeen=date;
            }
        }
        else firstSeen=stored;
        played=g_pUserPreferencesSystem->GetPreferenceInt(slot,"zmms_profile_rounds",0);
    }
    ui->SetDialogVariableString("ProfileJoined","profileJoined",firstSeen,p);
    ui->SetDialogVariableString("ProfileRounds","profileRounds",std::to_string(played),p);
    const int cash=p->m_pInGameMoneyServices?static_cast<int>(p->m_pInGameMoneyServices->m_iAccount):0;
    ui->SetDialogVariableString("ProfileMoney","profileMoney","$"+std::to_string(cash),p);
    for(int i=0;i<kNightfallPageSize;i++)
    {
        const int index=current*kNightfallPageSize+i;
        const bool visible=index<count;
        const bool extraLocked=page==EZMMenu::ExtraWeapons && visible && (g_paidMask[slot] & (1u<<index));
        const bool locked=extraLocked || rifleLocked || pistolLocked || (page==EZMMenu::Vip && index>=2 && g_ZMRifleChosen[slot]);
        const std::string n=std::to_string(i+1);
        ui->SetDialogVariableString("OptionText"+n,"optionText"+n,
            visible ? (locked ? "[LOCKED] " : "") + ZM_NightfallEntry(page,index,p) : "",p);
        ui->SetHasClass("OptionButton"+n,"hidden",!visible,p);
        ui->SetHasClass("OptionButton"+n,"chosen",locked,p);
        ui->SetHasClass("OptionButton"+n,"disabled",locked,p);
    }
}
// Authoritative zombie hit feedback: updated only when a human damages an actual zombie.
// Client assets are never trusted for health, damage, or selection.
static void ZM_NightfallZombieHit(CCSPlayerController* attacker, CCSPlayerPawn* victim, int damage)
{
    if(!attacker || !attacker->IsConnected() || !victim ||
       victim->m_iTeamNum()!=CS_TEAM_T || damage<=0) return;
    const int slot=attacker->GetPlayerSlot();
    if(slot<0 || slot>=MAX_PLAYERS || ZM_IsMenuOpen(slot)) return;
    if(g_flUniversalTime-g_NightfallLastHitTime[slot]<0.12f) return;
    g_NightfallLastHitTime[slot]=g_flUniversalTime;
    const int hp=std::max(0,static_cast<int>(victim->m_iHealth()));
    const int maxhp=std::max(1,static_cast<int>(victim->m_iMaxHealth()));
    const float ratio=std::clamp(static_cast<float>(hp)/maxhp,0.f,1.f);
    const int bars=std::clamp(static_cast<int>(std::ceil(ratio*10.f)),0,10);
    const char* color=ratio<=0.3f ? "#F05050" : (ratio<=0.6f ? "#E7C044" : "#44C66A");
    if(ZM_NightfallReady())
    {
        auto* ui=g_hNightfallLayout.Get();
        ui->SetDialogVariableString("HitCurrentHp","currentHp",std::to_string(hp),attacker);
        ui->SetDialogVariableString("HitMaxHp","maxHp",std::to_string(maxhp),attacker);
        ui->SetDialogVariableString("HitDamageText","hitDamage","-"+std::to_string(damage),attacker);
        for(int b=0;b<=10;b++)
            ui->SetHasClass("HitBarFill","hp"+std::to_string(b),b==bars,attacker);
        ui->SetHasClass("HitBanner","visible",true,attacker);
        const int epoch=++g_NightfallHitEpoch[slot];
        const CHandle<CCSPlayerController> handle=attacker->GetHandle();
        CTimer::Create(1.3f,TIMERFLAG_MAP|TIMERFLAG_ROUND,[handle,slot,epoch](){
            auto* player=handle.Get();
            if(player && slot>=0 && slot<MAX_PLAYERS && g_NightfallHitEpoch[slot]==epoch && ZM_NightfallReady())
                g_hNightfallLayout.Get()->SetHasClass("HitBanner","visible",false,player);
            return -1.f;
        });
    }
    else if(auto* ze=attacker->GetZEPlayer())
    {
        SendHudMessage(ze,1,EHudPriority::HitFeedback,
            "<span color='%s'>ZOMBIE %d / %d</span> <span color='#F08080'>-%d</span>",
            color,hp,maxhp,damage);
    }
}
// Show native-server-owned infection/count/round-win data through the Workshop.
static void ZM_NightfallPushHud()
{
    if(!ZM_NightfallReady() || !GetGlobals()) return;
    const int tick=static_cast<int>(g_flUniversalTime);
    if(tick==g_NightfallLastStatusTick) return;
    g_NightfallLastStatusTick=tick;
    int humans=0,zombies=0;
    for(int i=0;i<GetGlobals()->maxClients;i++)
    {
        auto* p=CCSPlayerController::FromSlot(i);
        if(!p || !p->IsConnected() || !p->GetPlayerPawn() || !p->GetPlayerPawn()->IsAlive()) continue;
        if(p->m_iTeamNum()==CS_TEAM_CT) humans++;
        else if(p->m_iTeamNum()==CS_TEAM_T) zombies++;
    }
    const bool countdown=g_cvarZMInfectCountdown.Get() &&
        g_ZMRoundState==EZMRoundState::ROUND_START && g_NightfallInfectionRemaining>0;
    const bool outbreak=g_ZMRoundState==EZMRoundState::POST_INFECTION && g_flUniversalTime>=g_NightfallOutbreakShowAt && g_flUniversalTime<g_NightfallOutbreakUntil;
    // CS2 default win banner is the sole winner announcement.
    auto* ui=g_hNightfallLayout.Get();
    for(int i=0;i<GetGlobals()->maxClients;i++)
    {
        auto* player=CCSPlayerController::FromSlot(i);
        if(!player || !player->IsConnected() || player->IsBot()) continue;
        const bool active=g_ZMRoundState!=EZMRoundState::ROUND_END;
        auto* subject=player->GetPlayerPawn() && player->GetPlayerPawn()->IsAlive()?player:g_observed[i].Get();
        const bool status=active && subject && subject->IsConnected() && subject->GetPlayerPawn() && subject->GetPlayerPawn()->IsAlive();
        ui->SetHasClass("TeamCountRoot","visible",active,player);
        ui->SetHasClass("MoneyHudRoot","visible",status,player);
        if(status)
        {
            static const char* ranks[]={"Player","VIP","Admin","Guardian","Boss","Owner"};
            const int cash=subject->m_pInGameMoneyServices?static_cast<int>(subject->m_pInGameMoneyServices->m_iAccount):0;
            std::string className="Human";
            if(subject->m_iTeamNum()==CS_TEAM_T){
                auto* ze=subject->GetZEPlayer();
                auto cls=ze?ze->GetActiveZRClass():nullptr;
                className=cls?cls->szClassName:"Zombie";
                for(const char* tag:{"[HP]","[Speed]","[SPEED]","[Jump]","[JUMP]"}){
                    size_t at;
                    while((at=className.find(tag))!=std::string::npos) className.erase(at,strlen(tag));
                }
                const auto first=className.find_first_not_of(" ");
                className=first==std::string::npos?"Zombie":className.substr(first,className.find_last_not_of(" ")-first+1);
            }
            std::string line=std::string("Rank: ")+ranks[ZM_AccountRank(subject)]+" | Class: "+
                className+" | Money: $"+std::to_string(cash);
            ui->SetDialogVariableString("MoneyHudValue","walletMoney",line,player);
        }
        ui->SetHasClass("MenuHintRoot","visible",g_ZMMenu[i]==EZMMenu::Closed,player);
        ui->SetDialogVariableString("HumanCountText","humans","HUMANS: "+std::to_string(humans),player);
        ui->SetDialogVariableString("ZombieCountText","zombies","ZOMBIES: "+std::to_string(zombies),player);
        const bool safe=g_safe && g_ZMRoundState==EZMRoundState::ROUND_START;
        const bool shown=safe || countdown || outbreak;
        ui->SetHasClass("CompactCountdownRoot","visible",shown,player);
        ui->SetHasClass("CompactCountdownRoot","outbreak-started",outbreak,player);
        ui->SetHasClass("CompactCountdownRoot","zombies-win",false,player);
        ui->SetHasClass("CompactCountdownRoot","humans-win",safe,player);
        if(shown)
        {
            const std::string msg=safe ? "SAFE NOW - THE VIRUS HAS NOT SPREAD YET" : outbreak?
                (g_NightfallOutbreakLead + (g_NightfallOutbreakPlayer.empty() ? "" : "\n") + g_NightfallOutbreakPlayer) :
                "INFECTION IN "+std::to_string(g_NightfallInfectionRemaining)+"s";
            ui->SetDialogVariableString("CompactCountdownText","countdown",msg,player);
        }
        // V4.7's large, duplicate winner panel is obsolete.
        // Default CS2 round winner banner only.
    }
}

static void ZM_NightfallNotifyInfection(CCSPlayerController* player)
{
    if(!ZM_NightfallReady() || !player || !player->IsConnected())return;
    const int slot=player->GetPlayerSlot();
    if(slot<0 || slot>=MAX_PLAYERS) return;
    auto* ui=g_hNightfallLayout.Get();
    ui->SetHasClass("InfectedRoot","visible",true,player);
    const int epoch=++g_NightfallInfectionEpoch[slot];
    const CHandle<CCSPlayerController> handle=player->GetHandle();
    CTimer::Create(2.4f,TIMERFLAG_MAP|TIMERFLAG_ROUND,[handle,slot,epoch](){
        auto* p=handle.Get();
        if(p && slot>=0 && slot<MAX_PLAYERS && g_NightfallInfectionEpoch[slot]==epoch && ZM_NightfallReady())
            g_hNightfallLayout.Get()->SetHasClass("InfectedRoot","visible",false,p);
        return -1.f;
    });
}
static void ZM_NightfallClose(CCSPlayerController* p)
{
    if(!p)return;
    const int slot=p->GetPlayerSlot();
    if(slot<0 || slot>=MAX_PLAYERS)return;
    g_ZMMenu[slot]=EZMMenu::Closed;
    g_NightfallPage[slot]=0;
    if(ZM_NightfallReady())
    {
        auto* ui=g_hNightfallLayout.Get();
        ui->SetHasClass("MenuRoot","opened",false,p);
        ui->SetHasClass("NightfallScreen","menu-open",false,p);
        ui->SetHasClass("MenuHintRoot","visible",true,p);
        ui->SetInputCaptureEnabled(false,p);
    }
}
static void ZM_NightfallCloseAll()
{
    if(!ZM_NightfallReady() || !GetGlobals())return;
    for(int i=0;i<GetGlobals()->maxClients;i++)
    {
        auto* p=CCSPlayerController::FromSlot(i);
        if(p && p->IsConnected() && !p->IsBot())ZM_NightfallClose(p);
    }
}
bool ZM_IsMenuOpen(int slot)
{
    return g_cvarZMEnable.Get() && ZM_NightfallReady() &&
           slot>=0 && slot<MAX_PLAYERS && g_ZMMenu[slot]!=EZMMenu::Closed;
}
static void ZM_Select(CCSPlayerController* p,int num);
// Native mouse clicks come from CS_UM_CustomHudClicked, not movement keys.
static float ZM_NightfallPoll()
{
    if(!g_cvarZMEnable.Get() || !ZM_NightfallReady() || !GetGlobals()) return 0.20f;
    ZM_NightfallPushHud();
    return 0.20f;
}
static void ZM_ShowMenu(CCSPlayerController* p,EZMMenu page);
static void ZM_NightfallClick(CCSPlayerController* p,CCSCustomHudLayout* layout,const std::string& button);
static void ZM_NightfallStartRound()
{
    g_NightfallInfectionRemaining=0;
    g_NightfallWinnerTeam=CS_TEAM_NONE;
    g_NightfallWinnerUntil=0.f;
    g_NightfallOutbreakUntil=0.f;
    g_NightfallOutbreakShowAt=0.f;
    g_NightfallOutbreakLead.clear();
    g_NightfallOutbreakPlayer.clear();
    ++g_NightfallOutbreakEpoch;
    g_NightfallLastStatusTick=-1;
    for(int i=0;i<MAX_PLAYERS;i++)
    {
        g_ZMMenu[i]=EZMMenu::Closed;
        g_NightfallPage[i]=0;
        g_NightfallHitEpoch[i]++;
        g_NightfallInfectionEpoch[i]++;
        for(int j=0;j<gunCount;j++) { g_paidWeapon[i][j].Set(nullptr); g_nextPaidShot[i][j]=0.f; }
        
        g_ZMUnlimitedClip[i]=false;
        g_ZMNoRecoil[i]=false;
        g_ZMRifleChosen[i]=false;
        g_paidMask[i]=0;
        g_ZMPistolChosen[i]=false;
        g_ZMAdrenalineUsed[i]=0;
        g_ZMAdrenalineActive[i]=false;
        g_ZMAdrenalineBaseSpeed[i]=0.f;
        g_ZMAdrenalineExpires[i]=0.f;
    }
    // A per-round server timer enforces each buyer's own purchased perk.
    CTimer::Create(0.12f,TIMERFLAG_MAP|TIMERFLAG_ROUND,[](){return ZM_SpecialItemThink();});
    if(!g_cvarZMNightfallWorkshop.Get()) return;
    if(!g_hNightfallLayout.Get())
        g_hNightfallLayout=CCSCustomHudLayout::Create("zm_ms/nightfall_menu","zmms_nightfall_ui");
    if(!g_hNightfallLayout.Get())
    {
        Message("[ZM.MS] NIGHTFALL Panorama layout unavailable; retaining native chat menus.\\n");
        return;
    }
    // Every new round clears per-player UI state as well as server cursor
    // state. Otherwise a menu or winner banner opened in the prior round can
    // remain visible after the round-scoped CTimer is cancelled.
    auto* ui=g_hNightfallLayout.Get();
    // The callback is registered on the current map's layout entity.
    ui->SetClickCallback([](CCSPlayerController* p,CCSCustomHudLayout* layout,const std::string& id){
        ZM_NightfallClick(p,layout,id);
    });
    if (GetGlobals())
    {
        for (int slot=0;slot<GetGlobals()->maxClients;slot++)
        {
            auto* player=CCSPlayerController::FromSlot(slot);
            if (!player || !player->IsConnected() || player->IsBot()) continue;
            ui->SetHasClass("MenuRoot","opened",false,player);
            ui->SetHasClass("NightfallScreen","menu-open",false,player);
            // Default CS2 round winner banner only.
            ui->SetHasClass("InfectedRoot","visible",false,player);
            ui->SetHasClass("HitBanner","visible",false,player);
            ui->SetHasClass("MenuHintRoot","visible",true,player);
            ui->SetInputCaptureEnabled(false,player);
        }
    }
    CTimer::Create(0.09f,TIMERFLAG_MAP|TIMERFLAG_ROUND,[](){return ZM_NightfallPoll();});
    // Every new round humans choose a rifle first, then a pistol.
    CTimer::Create(0.9f,TIMERFLAG_MAP|TIMERFLAG_ROUND,[](){
        if(!g_cvarZMEnable.Get() || g_ZMRoundState!=EZMRoundState::ROUND_START || !ZM_NightfallReady() || !GetGlobals()) return -1.f;
        for(int i=0;i<GetGlobals()->maxClients;i++)
        {
            auto* p=CCSPlayerController::FromSlot(i);
            if(p && p->IsConnected() && !p->IsBot() && p->m_iTeamNum()==CS_TEAM_CT &&
               p->GetPlayerPawn() && p->GetPlayerPawn()->IsAlive()) ZM_ShowMenu(p,EZMMenu::Guns);
        }
        return -1.f;
    });
}

static const char* const g_ZMGuns[] = {"weapon_ak47","weapon_m4a1","weapon_m4a1_silencer","weapon_awp","weapon_p90","weapon_xm1014","weapon_mp9","weapon_negev","weapon_m249","weapon_nova","weapon_mag7","weapon_sawedoff","weapon_aug","weapon_sg556"};
static const char* const g_ZMPistols[] = {"weapon_deagle","weapon_usp_silencer","weapon_glock","weapon_p250","weapon_fiveseven","weapon_tec9"};

static bool ZM_Valid(CCSPlayerController* p) { return g_cvarZMEnable.Get() && p && p->IsConnected(); }
static bool ZM_Allowed(CCSPlayerController* p, bool zombie)
{
	if (!ZM_Valid(p)) return false;
	if (p->m_iTeamNum() != (zombie ? CS_TEAM_T : CS_TEAM_CT))
	{
		ClientPrint(p, HUD_PRINTTALK, ZM_PREFIX "This menu is for %s only.", zombie ? "zombies" : "humans");
		return false;
	}
	CCSPlayerPawn* pawn = p->GetPlayerPawn();
	if (!pawn || !pawn->IsAlive() || g_ZMRoundState == EZMRoundState::ROUND_END)
	{
		ClientPrint(p, HUD_PRINTTALK, ZM_PREFIX "You must be alive in an active round.");
		return false;
	}
	return p->m_pInGameMoneyServices != nullptr;
}
static bool ZM_CanPay(CCSPlayerController* p, int price)
{
	if (!p || !p->m_pInGameMoneyServices) return false;
	int money = p->m_pInGameMoneyServices->m_iAccount;
	if (money < price)
	{
		ClientPrint(p, HUD_PRINTTALK, ZM_PREFIX "Not enough money ($%d needed, $%d available).", price, money);
        ZM_UserAudioOne(p,"zmms.audio.ui.no");
		return false;
	}
	return true;
}
static void ZM_ShowMenu(CCSPlayerController* p, EZMMenu page)
{
	if (!ZM_Valid(p)) return;
	int slot = p->GetPlayerSlot();
	if (slot < 0 || slot >= MAX_PLAYERS) return;
	bool requiresHuman = page == EZMMenu::Human || page == EZMMenu::GunCategories || page == EZMMenu::Guns || page == EZMMenu::ExtraWeapons || page == EZMMenu::Pistols || page == EZMMenu::HumanItems;
	bool requiresZombie = page == EZMMenu::Zombie || page == EZMMenu::ZombieItems;
	if ((requiresHuman && p->m_iTeamNum() != CS_TEAM_CT) || (requiresZombie && p->m_iTeamNum() != CS_TEAM_T))
	{
		ClientPrint(p, HUD_PRINTTALK, ZM_PREFIX "This menu is not available for your team.");
		return;
	}
	if (page==EZMMenu::Human || page==EZMMenu::Zombie) ZM_AccountAction(p,"role");
    g_ZMMenu[slot] = page;
	g_NightfallPage[slot]=0;
	if(ZM_NightfallReady()) { ZM_NightfallRefresh(p); return; }
	int money = p->m_pInGameMoneyServices ? static_cast<int>(p->m_pInGameMoneyServices->m_iAccount) : 0;
	switch (page)
	{
		case EZMMenu::Human:
			ClientPrint(p, HUD_PRINTTALK, ZM_PREFIX "HUMAN MENU | $%d", money);
			ClientPrint(p, HUD_PRINTTALK, " \x04!1\x01 Guns | \x04!2\x01 Extra Weapons | \x04!3\x01 Items");
            ClientPrint(p, HUD_PRINTTALK, " \x04!4\x01 Zombie Classes | \x04!5\x01 Profile | \x04!6\x01 Close");
			break;
		case EZMMenu::Zombie:
			ClientPrint(p, HUD_PRINTTALK, ZM_PREFIX "ZOMBIE MENU | $%d", money);
			ClientPrint(p, HUD_PRINTTALK, " \x04!1\x01 Zombie Items | \x04!2\x01 Zombie Classes | \x04!3\x01 Ability");
            ClientPrint(p, HUD_PRINTTALK, " \x04!4\x01 Profile | \x04!5\x01 Close");
			break;
		case EZMMenu::GunCategories:
            ClientPrint(p, HUD_PRINTTALK, ZM_PREFIX "GUNS MENU - choose a category");
            ClientPrint(p, HUD_PRINTTALK, " \x04!1\x01 Rifle Menu  |  \x04!2\x01 Pistol Menu");
            break;
		case EZMMenu::Guns:
        case EZMMenu::ExtraWeapons:
		case EZMMenu::Pistols: {
			bool guns=page!=EZMMenu::Pistols;
            bool extra=page==EZMMenu::ExtraWeapons;
            ClientPrint(p, HUD_PRINTTALK, ZM_PREFIX "%s | $%d",extra?"EXTRA WEAPONS":guns?"RIFLES":"PISTOLS",money);
            if(extra){
                for(int i=0;i<gunCount;i++) ClientPrint(p,HUD_PRINTTALK,"!%d %s",i+1,ZM_NightfallEntry(page,i,p).c_str());
                break;
            }
            for(int i=0;i<(guns?8:6);i++)
            {
                const WeaponInfo_t* info=FindWeaponInfoByClass(guns?g_ZMGuns[i+(extra?4:0)]:g_ZMPistols[i]);
				if (info) ClientPrint(p, HUD_PRINTTALK, " \x04!%d\x01 %s - $%d", i+1, info->m_pName, info->m_nPrice);
			}
			break;
		}
		case EZMMenu::HumanItems:
            ClientPrint(p, HUD_PRINTTALK, ZM_PREFIX "HUMAN SPECIAL ITEM SHOP | $%d", money);
            ClientPrint(p, HUD_PRINTTALK, " !1 Unlimited Clip $45 1x | !2 No Recoil $45 1x");
            ClientPrint(p, HUD_PRINTTALK, " !3 Adrenaline $15 5x | !4 Frost Grenade $30");
            ClientPrint(p, HUD_PRINTTALK, " !5 Napalm Grenade $35 | !6 Kevlar $20 | !7 Double Jump $50 | !8 Field Dressing $12");
            break;
		case EZMMenu::ZombieItems:
			ClientPrint(p, HUD_PRINTTALK, ZM_PREFIX "ZOMBIE ITEM SHOP | $%d", money);
			ClientPrint(p, HUD_PRINTTALK, " \x04!1\x01 Flesh repair +450 HP $26 | \x04!2\x01 Mutation +700 HP $45");
			ClientPrint(p, HUD_PRINTTALK, " \x04!3\x01 Rage +15%% speed $55 | \x04!4\x01 Blood rush +300 HP $20");
			ClientPrint(p, HUD_PRINTTALK, " \x04!5\x01 Bone armor +600 HP $36 | !6 Regenerate $60");
			break;
		case EZMMenu::Profile:
            ClientPrint(p,HUD_PRINTTALK,ZM_PREFIX "Profile displays in the mouse HUD. Select !1 to return.");
            break;
        case EZMMenu::ZombieClasses: {
            ClientPrint(p, HUD_PRINTTALK, ZM_PREFIX "ZOMBIE CLASSES (choice applies at next infection)");
			std::vector<std::shared_ptr<ZRClass>> classes;
			g_pZRPlayerClassManager->GetZRClassList(CS_TEAM_T, classes, p);
			int index=0;
			for (auto& cls : classes)
			{
				if (!cls || !cls->bEnabled || !V_stricmp(cls->szClassName.c_str(), "MotherZombie")) continue;
				if (++index > 8) break;
				ClientPrint(p, HUD_PRINTTALK, " \x04!%d\x01 %s - %d HP, speed %.2f", index, cls->szClassName.c_str(), cls->iHealth, cls->flSpeed);
			}
			if (!index) ClientPrint(p, HUD_PRINTTALK, ZM_PREFIX "No zombie classes available.");
			break;
		}
		default: return;
	}
	ClientPrint(p, HUD_PRINTTALK, ZM_PREFIX "Select with !1, !2... | !0 closes | !zmenu goes back.");
}
static bool ZM_BuyGun(CCSPlayerController* p, bool rifle, int num)
{
	if (!ZM_Allowed(p,false)) return false;
    const int slot=p->GetPlayerSlot();
    if(slot<0 || slot>=MAX_PLAYERS)return false;
    if(rifle ? g_ZMRifleChosen[slot] : g_ZMPistolChosen[slot])
    {
        ClientPrint(p,HUD_PRINTTALK,ZM_PREFIX "You have already selected a %s this round.",rifle?"rifle":"pistol");
        ZM_UserAudioOne(p,"zmms.audio.ui.no");
        return false;
    }
	if (rifle && num>12 && ZM_MenuRole(p)<1) return false;
	if (num < 1 || num > (rifle ? 14 : 6)) return false;
	const WeaponInfo_t* info = FindWeaponInfoByClass(rifle ? g_ZMGuns[num-1] : g_ZMPistols[num-1]);
	if (!info || !g_pZRWeaponConfig->FindWeapon(info->m_pClass))
	{
		ClientPrint(p, HUD_PRINTTALK, ZM_PREFIX "This weapon is disabled.");
		return false;
	}
	if (!g_cvarZMFreeRoundGuns.Get() && !ZM_CanPay(p,info->m_nPrice)) return false;
	CCSPlayerPawn* pawn=p->GetPlayerPawn();
	CCSPlayer_ItemServices* items=pawn->m_pItemServices();
	CCSPlayer_WeaponServices* weapons=pawn->m_pWeaponServices();
	if (!items || !weapons || !weapons->m_hMyWeapons()) return false;
	for (const auto& hWeapon : *weapons->m_hMyWeapons())
	{
		CBasePlayerWeapon* old=hWeapon.Get();
		if (old && old->GetWeaponVData() && old->GetWeaponVData()->m_GearSlot() == (rifle ? GEAR_SLOT_RIFLE : GEAR_SLOT_PISTOL))
		{
			weapons->DropWeapon(old);
			break;
		}
	}
	if (!items->GiveNamedItemAws(info->m_pClass))
	{
		ClientPrint(p, HUD_PRINTTALK, ZM_PREFIX "Could not equip. No money charged.");
		return false;
	}
	if (!g_cvarZMFreeRoundGuns.Get()) p->m_pInGameMoneyServices->m_iAccount = p->m_pInGameMoneyServices->m_iAccount - info->m_nPrice;
    if(rifle)g_ZMRifleChosen[slot]=true;
    else g_ZMPistolChosen[slot]=true;
	ClientPrint(p, HUD_PRINTTALK, ZM_PREFIX "Equipped \x04%s\x01%s.",info->m_pName,g_cvarZMFreeRoundGuns.Get()?"":" (purchased)");
    return true;
}
static float ZM_SpecialItemThink()
{
    if(!g_cvarZMEnable.Get() || !GetGlobals())return 0.12f;
    for(int slot=0;slot<GetGlobals()->maxClients;slot++)
    {
        if(!g_ZMUnlimitedClip[slot] && !g_ZMNoRecoil[slot] && !g_ZMAdrenalineActive[slot])continue;
        auto* p=CCSPlayerController::FromSlot(slot);
        if(!p || !p->IsConnected() || p->m_iTeamNum()!=CS_TEAM_CT ||
           !p->GetPlayerPawn() || !p->GetPlayerPawn()->IsAlive())
        {
            g_ZMUnlimitedClip[slot]=false;
            g_ZMNoRecoil[slot]=false;
            g_ZMAdrenalineActive[slot]=false;
            continue;
        }
        auto* pawn=p->GetPlayerPawn();
        auto* ze=p->GetZEPlayer();
        if(g_ZMAdrenalineActive[slot] && g_flUniversalTime>=g_ZMAdrenalineExpires[slot])
        {
            if(ze && g_ZMAdrenalineBaseSpeed[slot]>0.f)
                ze->SetMaxSpeed(g_ZMAdrenalineBaseSpeed[slot]);
            g_ZMAdrenalineActive[slot]=false;
        }
        if(!g_cvarZMWeaponPerks.Get())continue;
        auto* weapons=pawn->m_pWeaponServices();
        if(!weapons)continue;
        auto* weapon=weapons->m_hActiveWeapon().Get();
        if(!weapon || !weapon->GetWeaponVData())continue;
        auto* data=weapon->GetWeaponVData();
        if(data->m_GearSlot()!=GEAR_SLOT_RIFLE && data->m_GearSlot()!=GEAR_SLOT_PISTOL)continue;
        if(g_ZMUnlimitedClip[slot])
        {
            const int maxClip=data->m_iMaxClip1();
            if(maxClip>0 && maxClip<=255 && weapon->m_iClip1()>=0 && weapon->m_iClip1()<maxClip)
                weapon->m_iClip1=maxClip;
        }
        if(g_ZMNoRecoil[slot])
        {
            auto* aim=pawn->m_pAimPunchServices();
            if(aim)
            {
                aim->m_unpredictableBaseAngle()=QAngle(0.f,0.f,0.f);
                aim->m_predictableBaseAngle()=QAngle(0.f,0.f,0.f);
                aim->m_predictableBaseAngleVel()=QAngle(0.f,0.f,0.f);
            }
            // Current CS2 CCSWeaponBase schema: valid only for rifles/pistols.
            auto* gun=static_cast<CCSWeaponBase*>(weapon);
            gun->m_fAccuracyPenalty()=0.f;
            gun->m_iRecoilIndex()=0;
            gun->m_flRecoilIndex()=0.f;
        }
    }
    return 0.12f;
}
static void ZM_TrackPurchasedViewModel(CCSPlayerController* player, CBasePlayerWeapon* weapon, const char* model)
{
    const CHandle<CCSPlayerController> owner = player->GetHandle();
    const CHandle<CBaseEntity> purchased = weapon->GetHandle();
    CTimer::Create(0.1f, TIMERFLAG_MAP | TIMERFLAG_ROUND, [owner, purchased, model, applied = false]() mutable {
        auto* controller = owner.Get();
        auto* pawn = controller ? controller->GetPlayerPawn() : nullptr;
        auto* entity = purchased.Get();
        if (!pawn || !pawn->IsAlive() || pawn->m_iTeamNum() != CS_TEAM_CT || !entity)
            return -1.f;
        auto* weapons = pawn->m_pWeaponServices();
        if (!weapons || weapons->m_hActiveWeapon().Get() != entity)
        {
            applied = false;
            return 0.1f;
        }
        if (applied) return 0.1f;

        static const int servicesOffset = schema::GetOffset("CCSPlayerPawnBase",
            hash_32_fnv1a_const("CCSPlayerPawnBase"), "m_pViewModelServices", hash_32_fnv1a_const("m_pViewModelServices")).offset;
        static const int modelsOffset = schema::GetOffset("CCSPlayer_ViewModelServices",
            hash_32_fnv1a_const("CCSPlayer_ViewModelServices"), "m_hViewModel", hash_32_fnv1a_const("m_hViewModel")).offset;
        static const int weaponOffset = schema::GetOffset("CBaseViewModel",
            hash_32_fnv1a_const("CBaseViewModel"), "m_hWeapon", hash_32_fnv1a_const("m_hWeapon")).offset;
        if (servicesOffset <= 0 || modelsOffset <= 0 || weaponOffset <= 0) return -1.f;
        auto services = *reinterpret_cast<uintptr_t*>(reinterpret_cast<uintptr_t>(pawn) + servicesOffset);
        if (!services) return 0.1f;
        auto* view = reinterpret_cast<CHandle<CBaseEntity>*>(services + modelsOffset)->Get();
        if (!view || reinterpret_cast<CHandle<CBasePlayerWeapon>*>(
            reinterpret_cast<uintptr_t>(view) + weaponOffset)->Get() != entity)
            return 0.1f;
        static_cast<CBaseModelEntity*>(view)->SetModel(model);
        applied = true;
        return 0.1f;
    });
}

static bool ZM_BuyNightfallExtraWeapon(CCSPlayerController* p, int num)
{
    if(!ZM_Allowed(p,false)) return false;
    const int slot=p->GetPlayerSlot();
    if(slot<0 || slot>=MAX_PLAYERS) return false;

    if(num<1 || num>gunCount) return false;
    const int index=num-1;
    auto* buyer=p->GetZEPlayer();
    const uint64 id=buyer && buyer->IsAuthenticated() && buyer->GetSteamId()?buyer->GetSteamId64():0;
    if(id) g_paidMask[slot]|=g_roundPurchases[id];
    if(g_paidMask[slot] & (1u<<index)) {
        ClientPrint(p,HUD_PRINTTALK,ZM_PREFIX "You already bought this gun this round.");
        return false;
    }
    auto* script=g_projectiles.Get();
    if(!script || !script->GetName() || V_strcmp(script->GetName(),"nf_ballistics_ready")){
        ClientPrint(p,HUD_PRINTTALK,ZM_PREFIX "The Workshop weapon script is not ready. No charge.");
        return false;
    }
    if ((index==2 || index==8) && !g_pFullFileSystem->FileExists((std::string(index==2?boltModel:rocketModel)+"_c").c_str(),"GAME")){
        ClientPrint(p,HUD_PRINTTALK,ZM_PREFIX "Projectile model missing. No charge.");
        return false;
    }
    const auto& item=g_NightfallExtraWeapons[index];
    const std::string compiledModel = std::string(item.modelPath) + "_c";
    if (!g_pFullFileSystem || !g_pFullFileSystem->FileExists(compiledModel.c_str(), "GAME"))
    {
        ClientPrint(p, HUD_PRINTTALK, ZM_PREFIX "This weapon model is missing from the mounted Workshop addon. No money charged.");
        return false;
    }
    if(!ZM_CanPay(p,item.price)) return false;
    const WeaponInfo_t* info=FindWeaponInfoByClass(item.donorClass);
    if(!info || !g_pZRWeaponConfig || !g_pZRWeaponConfig->FindWeapon(item.donorClass))
    {
        ClientPrint(p,HUD_PRINTTALK,ZM_PREFIX "This extra weapon is disabled in the server weapon configuration.");
        return false;
    }

    auto* pawn=p->GetPlayerPawn();
    auto* items=pawn?pawn->m_pItemServices():nullptr;
    auto* weapons=pawn?pawn->m_pWeaponServices():nullptr;
    if(!pawn || !items || !weapons || !weapons->m_hMyWeapons()) return false;
    for(const auto& handle:*weapons->m_hMyWeapons())
    {
        CBasePlayerWeapon* old=handle.Get();
        if(old && old->GetWeaponVData() && old->GetWeaponVData()->m_GearSlot()==GEAR_SLOT_RIFLE)
        {
            weapons->DropWeapon(old);
            for(int j=0;j<gunCount;j++) if(g_paidWeapon[slot][j].Get()==old) old->Remove();
            break;
        }
    }

    CBasePlayerWeapon* weapon=items->GiveNamedItemAws(item.donorClass);
    if(!weapon)
    {
        ClientPrint(p,HUD_PRINTTALK,ZM_PREFIX "Could not equip. No money charged.");
        return false;
    }

    weapon->SetModel(item.modelPath);
    weapons->SelectItem(weapon);
    ZM_TrackPurchasedViewModel(p, weapon, item.modelPath);
    weapon->Disarm();
    g_paidWeapon[slot][index].Set(weapon);
    g_magazine[slot][index]=magazineSize[index];
    g_paidMask[slot]|=1u<<index;
    if(id) g_roundPurchases[id]=g_paidMask[slot];
    p->m_pInGameMoneyServices->m_iAccount=p->m_pInGameMoneyServices->m_iAccount-item.price;
    ClientPrint(p,HUD_PRINTTALK,ZM_PREFIX "Equipped %s for $%d (%d damage per hit).",
        item.name,item.price,item.damage);
    return true;
}

void ZM_NightfallApplyExtraWeaponDamage(CCSPlayerController* attacker, CTakeDamageInfo* damageInfo)
{
    if(!attacker || !damageInfo) return;
    const int slot=attacker->GetPlayerSlot();
    if(slot<0 || slot>=MAX_PLAYERS) return;
    for(int j=0;j<gunCount;j++)
        if(g_paidWeapon[slot][j].Get() && damageInfo->m_hAbility.Get()==g_paidWeapon[slot][j].Get())
            damageInfo->m_flDamage=0.f; // The workshop trace applies the paid shot once.

}

static void ZM_BuyItem(CCSPlayerController* p, bool zombie, int num)
{
    if(!ZM_Allowed(p,zombie))return;
    const int slot=p->GetPlayerSlot();
    if(slot<0 || slot>=MAX_PLAYERS)return;
    int cost=0;
    if(zombie)
    {
        const int costs[]={26,45,55,20,36,60,75};
        if(num<1 || num>7)return;
        cost=costs[num-1];
    }
    else
    {
        if (num==7) { ZM_AccountAction(p,"jump"); return; }
        const int costs[]={45,45,15,30,35,20,50,12};
        if(num<1 || num>8)return;
        cost=costs[num-1];
        if((num==1 && g_ZMUnlimitedClip[slot]) ||
           (num==2 && g_ZMNoRecoil[slot]) ||
           (num==3 && g_ZMAdrenalineUsed[slot]>=kZMAdrenalineMaxUses))
        {
            ClientPrint(p,HUD_PRINTTALK,ZM_PREFIX "Item purchase limit reached for this round.");
            ZM_UserAudioOne(p,"zmms.audio.ui.no");
            return;
        }
        if((num==1 || num==2) && !g_cvarZMWeaponPerks.Get())
        {
            ClientPrint(p,HUD_PRINTTALK,ZM_PREFIX "Weapon perks disabled by server configuration.");
            return;
        }
    }
    if(!ZM_CanPay(p,cost))return;
    auto* pawn=p->GetPlayerPawn();
    if(!pawn)return;
    bool success=false;
    if(!zombie)
    {
        if(num==1){g_ZMUnlimitedClip[slot]=true;success=true;}
        else if(num==2){g_ZMNoRecoil[slot]=true;success=true;}
        else if(num==3)
        {
            pawn->m_iHealth=std::min(200,static_cast<int>(pawn->m_iHealth())+35);
            auto* ze=p->GetZEPlayer();
            if(ze)
            {
                if(!g_ZMAdrenalineActive[slot])g_ZMAdrenalineBaseSpeed[slot]=ze->GetMaxSpeed();
                if(g_ZMAdrenalineBaseSpeed[slot]>0.f)
                    ze->SetMaxSpeed(g_ZMAdrenalineBaseSpeed[slot]*1.12f);
                g_ZMAdrenalineActive[slot]=true;
                g_ZMAdrenalineExpires[slot]=g_flUniversalTime+6.f;
            }
            g_ZMAdrenalineUsed[slot]++;
            success=true;
        }
        else if(num==8 && pawn->m_iHealth()<pawn->m_iMaxHealth())
        {
            pawn->m_iHealth=std::min(static_cast<int>(pawn->m_iMaxHealth()),static_cast<int>(pawn->m_iHealth())+30);
            success=true;
        }
        else if(num==4 || num==5)
        {
            auto* services=pawn->m_pItemServices();
            if(services)success=services->GiveNamedItem(num==4?"weapon_decoy":"weapon_molotov")!=nullptr;
        }
        else if(num==6)
        {
            auto* services=pawn->m_pItemServices();
            if(services)success=services->GiveNamedItem("item_kevlar")!=nullptr;
        }
    }
    else
    {
        if(num==7 && g_ZMRoundState==EZMRoundState::POST_INFECTION && g_ZMSpecialRound==ZMSpecialRound::NONE)
        {
            for(int i=0;i<GetGlobals()->maxClients;i++)
            {
                auto* other=CCSPlayerController::FromSlot(i);
                if(other && other!=p && other->IsConnected() && other->m_iTeamNum()==CS_TEAM_T && other->GetPlayerPawn() && other->GetPlayerPawn()->IsAlive())
                {
                    ZM_Cure(p);
                    ZM_StripAndGiveKnife(pawn);
                    success=p->m_iTeamNum()==CS_TEAM_CT;
                    if(success) ZM_NightfallClose(p);
                    break;
                }
            }
        }
        else if(num==6 && pawn->m_iHealth()<pawn->m_iMaxHealth())
        {
            pawn->m_iHealth=pawn->m_iMaxHealth();
            success=true;
        }
        else if((num==1 || num==2 || num==4 || num==5) && pawn->m_iHealth()<7100)
        {
            const int add=num==1?450:num==2?700:num==4?300:600;
            pawn->m_iMaxHealth=std::min(7100,static_cast<int>(pawn->m_iMaxHealth())+add);
            pawn->m_iHealth=std::min(static_cast<int>(pawn->m_iMaxHealth()),static_cast<int>(pawn->m_iHealth())+add);
            success=true;
        }
        else if(num==3)
        {
            auto* ze=p->GetZEPlayer();
            auto cls=ze?ze->GetActiveZRClass():nullptr;
            if(ze && cls && ze->GetMaxSpeed()<cls->flSpeed*1.149f)
            {ze->SetMaxSpeed(cls->flSpeed*1.15f);success=true;}
        }
    }
    if(!success)
    {
        ClientPrint(p,HUD_PRINTTALK,ZM_PREFIX "Item unavailable or at its limit. No money charged.");
        ZM_UserAudioOne(p,"zmms.audio.ui.no");
        return;
    }
    p->m_pInGameMoneyServices->m_iAccount=p->m_pInGameMoneyServices->m_iAccount-cost;
    ClientPrint(p,HUD_PRINTTALK,ZM_PREFIX "Purchased for $%d. Balance: $%d.",cost,
        static_cast<int>(p->m_pInGameMoneyServices->m_iAccount));
}
static void ZM_ChooseZombieClass(CCSPlayerController* p,int num)
{
    if (!ZM_Valid(p)) return;
    std::vector<std::shared_ptr<ZRClass>> classes;
    g_pZRPlayerClassManager->GetZRClassList(CS_TEAM_T,classes,nullptr);
    int index=0;
    for (auto& cls:classes)
    {
        if (!ZM_IsMenuZombieClass(cls)) continue;
        if (++index == num)
        {
            if (!cls->IsApplicableTo(p))
            {
                ClientPrint(p,HUD_PRINTTALK,ZM_PREFIX "This zombie class is only for [%s].", cls->szClassName=="SuperDemonVIP"?"VIP":cls->szClassName=="SuperDemonBoss"?"BOSS":"ADMIN");
                return;
            }
            g_pUserPreferencesSystem->SetPreference(p->GetPlayerSlot(),ZOMBIE_CLASS_KEY_NAME,cls->szClassName.c_str());
            ClientPrint(p,HUD_PRINTTALK,ZM_PREFIX "Selected %s for your next infection.",cls->szClassName.c_str());
            return;
        }
    }
    ClientPrint(p,HUD_PRINTTALK,ZM_PREFIX "Invalid zombie class number.");
}
static void ZM_Select(CCSPlayerController* p,int num)
{
    if(!ZM_Valid(p))return;
    const int slot=p->GetPlayerSlot();
    if(slot<0 || slot>=MAX_PLAYERS)return;
    if(num==0){ZM_NightfallClose(p);return;}
    if(num<1 || num>ZM_NightfallCount(g_ZMMenu[slot],p))return;
    switch(g_ZMMenu[slot])
    {
        case EZMMenu::Human:
            if(p->m_iTeamNum()!=CS_TEAM_CT)break;
            if(num==1)ZM_ShowMenu(p,EZMMenu::GunCategories);
            else if(num==2)ZM_ShowMenu(p,EZMMenu::ExtraWeapons);
            else if(num==3)ZM_ShowMenu(p,EZMMenu::HumanItems);
            else if(num==4)ZM_ShowMenu(p,EZMMenu::ZombieClasses);
            else if(num==5)ZM_ShowMenu(p,EZMMenu::Profile);
            else if(num==6)ZM_NightfallClose(p);
            else if(num>6) { if(num==7) ZM_ShowMenu(p,EZMMenu::Vip); else ZM_ShowMenu(p,EZMMenu::Admin); }
            return;
        case EZMMenu::Zombie:
            if(p->m_iTeamNum()!=CS_TEAM_T)break;
            if(num==1)ZM_ShowMenu(p,EZMMenu::ZombieItems);
            else if(num==2)ZM_ShowMenu(p,EZMMenu::ZombieClasses);
            else if(num==3){ZMMS_UseAbility(p);ZM_NightfallClose(p);}
            else if(num==4)ZM_ShowMenu(p,EZMMenu::Profile);
            else if(num==5)ZM_NightfallClose(p);
            else if(num>5) { if(num==6) ZM_ShowMenu(p,EZMMenu::Vip); else ZM_ShowMenu(p,EZMMenu::Admin); }
            return;
        case EZMMenu::GunCategories:
            if(p->m_iTeamNum()!=CS_TEAM_CT)break;
            if(num==1)ZM_ShowMenu(p,EZMMenu::Guns);
            else if(num==2)ZM_ShowMenu(p,EZMMenu::Pistols);
            return;
        case EZMMenu::ExtraWeapons:
            if(ZM_BuyNightfallExtraWeapon(p,num)) ZM_ShowMenu(p,EZMMenu::ExtraWeapons);
            return;
        case EZMMenu::Guns:
            if(ZM_BuyGun(p,true,num))ZM_ShowMenu(p,EZMMenu::Pistols);
            return;
        case EZMMenu::Pistols:
            if(ZM_BuyGun(p,false,num))ZM_NightfallClose(p);
            return;
        case EZMMenu::Admin:
            if (ZM_MenuRole(p)<2) { ZM_NightfallClose(p); return; }
            if(num==7) { ZM_NightfallClose(p); ZM_AccountAction(p,"admin"); }
            else if(g_ZMRoundState==EZMRoundState::ROUND_START)
            {
                const std::string action="queue"+std::to_string(num-1);
                ZM_AccountAction(p,action.c_str());
            }
            else ClientPrint(p,HUD_PRINTTALK,ZM_PREFIX "Choose a mode during the next countdown.");
            return;
        case EZMMenu::Vip:
            if (ZM_MenuRole(p)<1) { ZM_NightfallClose(p); return; }
            if (num>=3) { if(ZM_BuyGun(p,true,10+num))ZM_ShowMenu(p,EZMMenu::Pistols); }
            else ZM_AccountAction(p,num==1?"vipjump":"viparmor");
            return;
        case EZMMenu::HumanItems:ZM_BuyItem(p,false,num);return;
        case EZMMenu::ZombieItems:ZM_BuyItem(p,true,num);return;
        case EZMMenu::ZombieClasses:
            ZM_ChooseZombieClass(p,num);
            ZM_NightfallClose(p);
            return;
        case EZMMenu::Profile:
            if(num==1)ZM_ShowMenu(p,p->m_iTeamNum()==CS_TEAM_T?EZMMenu::Zombie:EZMMenu::Human);
            return;
        default:break;
    }
}
static void ZM_NightfallClick(CCSPlayerController* p,CCSCustomHudLayout* layout,const std::string& button)
{
    if(!ZM_Valid(p) || !ZM_NightfallReady() || layout!=g_hNightfallLayout.Get())return;
    const int slot=p->GetPlayerSlot();
    if(slot<0 || slot>=MAX_PLAYERS || g_ZMMenu[slot]==EZMMenu::Closed)return;
    const EZMMenu page=g_ZMMenu[slot];
    if(button=="BtnClose" || button=="BtnBackdrop")
    {ZM_NightfallClose(p);return;}
    if(button=="BtnMain")
    {
        ZM_NightfallPlayMenuSound(p,true);
        ZM_ShowMenu(p,p->m_iTeamNum()==CS_TEAM_T?EZMMenu::Zombie:EZMMenu::Human);
        return;
    }
    if(button=="BtnProfile")
    {
        ZM_NightfallPlayMenuSound(p,true);
        ZM_ShowMenu(p,EZMMenu::Profile);
        return;
    }
    if(button=="BtnBack")
    {
        ZM_NightfallPlayMenuSound(p,true);
        EZMMenu parent=p->m_iTeamNum()==CS_TEAM_T?EZMMenu::Zombie:EZMMenu::Human;
        if(page==EZMMenu::Guns || page==EZMMenu::Pistols)parent=EZMMenu::GunCategories;
        ZM_ShowMenu(p,parent);
        return;
    }
    const int count=ZM_NightfallCount(page,p);
    const int maxPage=std::max(0,(count+kNightfallPageSize-1)/kNightfallPageSize-1);
    if(button=="BtnPagePrev" || button=="BtnPageNext")
    {
        const int next=g_NightfallPage[slot]+(button=="BtnPageNext"?1:-1);
        if(next>=0 && next<=maxPage)
        {
            g_NightfallPage[slot]=next;
            ZM_NightfallPlayMenuSound(p);
            ZM_NightfallRefresh(p);
        }
        return;
    }
    const std::string prefix="OptionButton";
    if(button.size()==prefix.size()+1 && button.compare(0,prefix.size(),prefix)==0 &&
       button[prefix.size()]>='1' && button[prefix.size()]<='6')
    {
        const int option=g_NightfallPage[slot]*kNightfallPageSize+button[prefix.size()]-'0';
        if(option>=1 && option<=count)
        {
            ZM_NightfallPlayMenuSound(p,true);
            ZM_Select(p,option);
        }
    }
}
bool ZM_ToggleVision(CCSPlayerController* p)
{
    if (!ZM_Allowed(p,true)) return false;
    const int slot=p->GetPlayerSlot();
    g_visionOff[slot]=!g_visionOff[slot];
    if(g_visionOff[slot]) ZM_RemoveZombieRedVision(slot);
    else ZM_EnsureZombieRedVision(p->GetPlayerPawn(),slot);
    return true;
}
CBarnLight* ZM_VisionLight(int slot) { return slot>=0 && slot<64 ? g_hZombieRedVisionLights[slot].Get() : nullptr; }
CON_COMMAND_CHAT(zlight,"- Toggle zombie night vision") { ZM_ToggleVision(player); }
CON_COMMAND_CHAT(flashlight,"- Toggle your flashlight") {
    if(!ZM_Valid(player) || !g_cvarFlashLightEnable.Get() || !player->GetPlayerPawn() || !player->GetPlayerPawn()->IsAlive())return;
    if(auto* ze=player->GetZEPlayer())
    {
        if(!ze->GetFlashLight())ze->SpawnFlashLight();
        if(ze->GetFlashLight())ze->ToggleFlashLight();
    }
}
CON_COMMAND_CHAT(zmenu,"- Toggle mouse menu") {
    if(!ZM_Valid(player))return;
    const int slot=player->GetPlayerSlot();
    if(ZM_NightfallReady() && slot>=0 && slot<MAX_PLAYERS && g_ZMMenu[slot]!=EZMMenu::Closed)
    {ZM_NightfallClose(player);return;}
	if (player->m_iTeamNum()==CS_TEAM_CT) ZM_ShowMenu(player,EZMMenu::Human);
	else if (player->m_iTeamNum()==CS_TEAM_T) ZM_ShowMenu(player,EZMMenu::Zombie);
	else ClientPrint(player,HUD_PRINTTALK,ZM_PREFIX "Join a team. You may choose a class with !zombieclass.");
}
CON_COMMAND_CHAT(guns,"- Human guns menu") {
	if (!ZM_Valid(player)) return;
	if (args.ArgC()>1) ZM_BuyGun(player,true,atoi(args[1]));
	else ZM_ShowMenu(player,EZMMenu::GunCategories);
}
CON_COMMAND_CHAT(pistols,"- Human pistols menu") {
	if (!ZM_Valid(player)) return;
	if (args.ArgC()>1) ZM_BuyGun(player,false,atoi(args[1]));
	else ZM_ShowMenu(player,EZMMenu::Pistols);
}
CON_COMMAND_CHAT(itemshop,"- Human/zombie-only item shop") {
	if (!ZM_Valid(player)) return;
	if (player->m_iTeamNum()==CS_TEAM_CT) {
		if (args.ArgC()>1) ZM_BuyItem(player,false,atoi(args[1]));
		else ZM_ShowMenu(player,EZMMenu::HumanItems);
	} else if (player->m_iTeamNum()==CS_TEAM_T) {
		if (args.ArgC()>1) ZM_BuyItem(player,true,atoi(args[1]));
		else ZM_ShowMenu(player,EZMMenu::ZombieItems);
	} else ClientPrint(player,HUD_PRINTTALK,ZM_PREFIX "Item shop is only available to playing teams.");
}
CON_COMMAND_CHAT(zombieclass,"- Choose zombie class before infection") {
	if (!ZM_Valid(player)) return;
	if (args.ArgC()>1) ZM_ChooseZombieClass(player,atoi(args[1]));
	else ZM_ShowMenu(player,EZMMenu::ZombieClasses);
}
CON_COMMAND_CHAT(zmselect,"- Select numbered menu option") {
	if (!ZM_Valid(player)) return;
	if (args.ArgC()>1) ZM_Select(player,atoi(args[1]));
	else ClientPrint(player,HUD_PRINTTALK,ZM_PREFIX "Usage: !zmselect 1");
}
static void ZM_NumberOption(const CCommand& args,CCSPlayerController* player) {
	if (player && args.ArgC()>0) ZM_Select(player,atoi(args[0]));
}
static bool g_ZMNumberMenuCommands = []() {
	for(int n=0;n<=8;n++) {
		std::string number=std::to_string(n);
		CChatCommand::Create(number.c_str(),ZM_NumberOption,"- ZM.MS menu option",ADMFLAG_NONE,CMDFLAG_NOHELP);
	}
	CChatCommand::Create("shop",itemshop_callback,"- Team item shop");
	CChatCommand::Create("select",zmselect_callback,"- Select menu option");
	return true;
}();

CON_COMMAND_CHAT(zmsounds, "- Toggle zombie sounds")
{
	if (!player)
	{
		ClientPrint(player, HUD_PRINTCONSOLE, ZM_PREFIX "You cannot use this command from the server console.");
		return;
	}

	int iPlayer = player->GetPlayerSlot();
	EZSoundsType state = g_playerManager->GetPlayerZSoundsMode(iPlayer);

	if (state == EZSoundsType::ON)
	{
		state = EZSoundsType::INFECT_ONLY;
		ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "Zombie sounds\x04 enabled\x10 (Infect sounds only).");
	}
	else if (state == EZSoundsType::INFECT_ONLY)
	{
		state = EZSoundsType::OFF;
		ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "Zombie sounds\x07 disabled.");
	}
	else if (state == EZSoundsType::OFF)
	{
		state = EZSoundsType::ON;
		ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "Zombie sounds\x04 enabled.");
	}

	g_playerManager->SetPlayerZSounds(iPlayer, state);
}

void ConVarZMEnableChange(CConVar<bool>* cvar, CSplitScreenSlot nSlot, const bool* pNewValue, const bool* pOldValue)
{
	const char* message = "Cannot enable ZombieMod and Zombie:Reborn enabled at the same time.\n";

	if (!V_strcmp(cvar->GetName(), g_cvarZMEnable.GetName()))
	{
		if (*pNewValue == true && g_cvarEnableZR.Get())
		{
			cvar->Set(false);
			Message(message);
			return;
		}
	}

	if (!V_strcmp(cvar->GetName(), g_cvarEnableZR.GetName()))
	{
		if (*pNewValue == true && g_cvarZMEnable.Get())
		{
			cvar->Set(false);
			Message(message);
			return;
		}
	}
}

CON_COMMAND_CHAT(zmtele, "- Teleport to spawn")
{
	// Silently return so the command is completely hidden
	if (!g_cvarZMEnable.Get())
		return;

	if (!player)
	{
		ClientPrint(player, HUD_PRINTCONSOLE, ZM_PREFIX "You cannot use this command from the server console.");
		return;
	}

	// Check if command is enabled for humans
	if (!g_cvarZMZteleHuman.Get() && player->m_iTeamNum() == CS_TEAM_CT)
	{
		ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "You cannot use this command as a human.");
		return;
	}

	// Check if command is enabled for zombies
	if (!g_cvarZMZteleZombie.Get() && player->m_iTeamNum() == CS_TEAM_T)
	{
		ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "You cannot use this command as a zombie.");
		return;
	}

	if (g_cvarZMZteleHuman.Get() && player->m_iTeamNum() == CS_TEAM_CT)
	{
		if (g_cvarZMTeleHumanBefore.Get() && !g_cvarZMTeleHumanAfter.Get() && g_ZMRoundState == EZMRoundState::POST_INFECTION)
		{
			ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "You can only use this command as a human before a zombie has been chosen.");
			return;
		}
		if (!g_cvarZMTeleHumanBefore.Get() && g_cvarZMTeleHumanAfter.Get() && g_ZMRoundState != EZMRoundState::POST_INFECTION)
		{
			ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "You can only use this command as a human after a zombie has been chosen.");
			return;
		}
	}

	std::vector<SpawnPoint*> spawns = ZM_GetSpawns();
	if (!spawns.size())
	{
		ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "There are no spawns!");
		return;
	}

	// Pick and get random spawnpoint
	int randomindex = rand() % spawns.size();
	CHandle<SpawnPoint> spawnHandle = spawns[randomindex]->GetHandle();

	// Here's where the mess starts
	CBasePlayerPawn* pPawn = player->GetPawn();

	if (!pPawn)
		return;

	if (!pPawn->IsAlive())
	{
		ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "You cannot teleport when dead!");
		return;
	}

	int iSlot = player->GetPlayerSlot();
	ZEPlayer* pPlayer = g_playerManager->GetPlayer(iSlot);
	if (!pPlayer)
	{
		Message("Engine failed to find ZEPlayer for ztele");
		return;
	}

	if (player->m_iTeamNum() == CS_TEAM_CT && pPlayer->GetHumanTeleUsages() >= g_cvarZMTeleMaxHuman.Get())
	{
		ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "You have already teleported this round more than the maximum allowed number of times for a human (%d)!", g_cvarZMTeleMaxHuman.Get());
		return;
	}

	if (player->m_iTeamNum() == CS_TEAM_T && pPlayer->GetZombieTeleUsages() >= g_cvarZMTeleMaxZombie.Get())
	{
		ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "You have already teleported this round more than the maximum allowed number of times for a zombie (%d)!", g_cvarZMTeleMaxZombie.Get());
		return;
	}

	// Get initial player position so we can do distance check
	Vector initialpos = pPawn->GetAbsOrigin();

	float timeToTele = 0.0f;

	if (!pPlayer->IsInfected())
	{
		pPlayer->SetHumanTeleUsages(pPlayer->GetHumanTeleUsages() + 1);
		timeToTele = g_cvarZMTeleDelayHuman.Get();
	}
	else if (pPlayer->IsInfected())
	{
		pPlayer->SetZombieTeleUsages(pPlayer->GetZombieTeleUsages() + 1);
		timeToTele = g_cvarZMTeleDelayZombie.Get();
	}
	else
	{
		// Should not happen but what if...
		timeToTele = 5.0f;
	}

	ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "Teleporting to spawn in %.2f seconds.", timeToTele);

	CHandle<CCSPlayerPawn> pawnHandle = pPawn->GetHandle();

	CTimer::Create(timeToTele, TIMERFLAG_MAP | TIMERFLAG_ROUND, [spawnHandle, pawnHandle, initialpos]() {
		CCSPlayerPawn* pPawn = pawnHandle.Get();
		SpawnPoint* pSpawn = spawnHandle.Get();

		if (!pPawn || !pSpawn)
			return -1.0f;

		Vector endpos = pPawn->GetAbsOrigin();

		if (initialpos.DistTo(endpos) < g_cvarZMMaxZteleDistance.Get())
		{
			Vector origin = pSpawn->GetAbsOrigin();
			QAngle rotation = pSpawn->GetAbsRotation();

			pPawn->Teleport(&origin, &rotation, nullptr);
			ClientPrint(pPawn->GetOriginalController(), HUD_PRINTTALK, ZM_PREFIX "You have been teleported to spawn.");
		}
		else
		{
			ClientPrint(pPawn->GetOriginalController(), HUD_PRINTTALK, ZM_PREFIX "Teleport failed! You moved too far.");
		}

		return -1.0f;
	});
}

CON_COMMAND_CHAT(zmclass, "<teamname/class name/number> - Find and select your ZM classes")
{
	// Silently return so the command is completely hidden
	if (!g_cvarZMEnable.Get())
		return;

	if (!player)
	{
		ClientPrint(player, HUD_PRINTCONSOLE, ZM_PREFIX "You cannot use this command from the server console.");
		return;
	}

	std::vector<std::shared_ptr<ZRClass>> vecClasses;
	int iSlot = player->GetPlayerSlot();
	bool bListingZombie = true;
	bool bListingHuman = true;

	if (args.ArgC() > 1)
	{
		bListingZombie = !V_strcasecmp(args[1], "zombie") || !V_strcasecmp(args[1], "zm") || !V_strcasecmp(args[1], "z");
		bListingHuman = !V_strcasecmp(args[1], "human") || !V_strcasecmp(args[1], "hm") || !V_strcasecmp(args[1], "h");
	}

	g_pZRPlayerClassManager->GetZRClassList(CS_TEAM_NONE, vecClasses, player);

	if (bListingZombie || bListingHuman)
	{
		for (int team = CS_TEAM_T; team <= CS_TEAM_CT; team++)
		{
			if ((team == CS_TEAM_T && !bListingZombie) || (team == CS_TEAM_CT && !bListingHuman))
				continue;

			const char* sTeamName = team == CS_TEAM_CT ? "Human" : "Zombie";
			const char* sCurrentClass = g_pUserPreferencesSystem->GetPreference(iSlot, team == CS_TEAM_CT ? HUMAN_CLASS_KEY_NAME : ZOMBIE_CLASS_KEY_NAME);

			if (sCurrentClass[0] != '\0')
				ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "Your current %s class is: \x10%s\x1. Available classes:", sTeamName, sCurrentClass);
			else
				ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "Available %s classes:", sTeamName);

			for (int i = 0; i < vecClasses.size(); i++)
				if (vecClasses[i]->iTeam == team)
					ClientPrint(player, HUD_PRINTTALK, "%i. %s", i + 1, vecClasses[i]->szClassName.c_str());
		}

		ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "Select a class using \x2!zclass <class name/number>");
		return;
	}

	for (int i = 0; i < vecClasses.size(); i++)
	{
		const char* sClassName = vecClasses[i]->szClassName.c_str();
		bool bClassMatches = !V_stricmp(sClassName, args[1]) || (V_StringToInt32(args[1], -1, NULL, NULL, PARSING_FLAG_SKIP_WARNING) - 1) == i;
		std::shared_ptr<ZRClass> pClass = vecClasses[i];

		if (bClassMatches)
		{
			if (!V_stricmp(sClassName, "MotherZombie")) { ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "Mother Zombie cannot be selected manually."); return; }
			ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "Your %s class is now set to \x10%s\x1.", pClass->iTeam == CS_TEAM_CT ? "Human" : "Zombie", sClassName);
			g_pUserPreferencesSystem->SetPreference(iSlot, pClass->iTeam == CS_TEAM_CT ? HUMAN_CLASS_KEY_NAME : ZOMBIE_CLASS_KEY_NAME, sClassName);
			return;
		}
	}

	ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "No available classes matched \x10%s\x1.", args[1]);
}

CON_COMMAND_CHAT_FLAGS(zminfect, "- Infect a player", ADMFLAG_GENERIC)
{
	// Silently return so the command is completely hidden
	if (!g_cvarZMEnable.Get())
		return;

	if (args.ArgC() < 2)
	{
		ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "Usage: !infect <name>");
		return;
	}

	if (g_ZMRoundState == EZMRoundState::ROUND_END)
	{
		ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "The round is already over!");
		return;
	}

	int iNumClients = 0;
	int pSlots[MAX_PLAYERS];
	ETargetType nType;

	if (!g_playerManager->CanTargetPlayers(player, args[1], iNumClients, pSlots, NO_TERRORIST | NO_DEAD, nType))
		return;

	std::string strCommandPlayerName = player ? player->GetPlayerName() : CONSOLE_NAME;
	std::vector<SpawnPoint*> spawns = ZM_GetSpawns();

	if (g_cvarZMInfectSpawnType.Get() == (int)EZMSpawnType::ZM_RESPAWN && !spawns.size())
	{
		ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "There are no spawns!");
		return;
	}

	for (int i = 0; i < iNumClients; i++)
	{
		CCSPlayerController* pTarget = CCSPlayerController::FromSlot(pSlots[i]);
		CCSPlayerPawn* pPawn = (CCSPlayerPawn*)pTarget->GetPawn();

		if (g_ZMRoundState == EZMRoundState::ROUND_START)
			ZM_InfectMotherZombie(pTarget, spawns);
		else
			ZM_Infect(pTarget, pTarget, true);

		if (iNumClients == 1)
			PrintSingleAdminAction(strCommandPlayerName, pTarget->GetPlayerName(), "infected", g_ZMRoundState == EZMRoundState::ROUND_START ? " as a mother zombie" : "", ZM_PREFIX);
	}
	if (iNumClients > 1)
		PrintMultiAdminAction(nType, strCommandPlayerName, "infected", g_ZMRoundState == EZMRoundState::ROUND_START ? " as mother zombies" : "", ZM_PREFIX);

	// Note we skip MZ immunity when first infection is manually triggered
	if (g_ZMRoundState == EZMRoundState::ROUND_START)
	{
		if (g_cvarZMRespawnDelay.Get() < 0.0f)
			g_bRespawnEnabled = false;

		g_ZMRoundState = EZMRoundState::POST_INFECTION;
		// Admin-triggered first infections get the same red announcement.
		if (iNumClients > 0)
		{
			auto* first = CCSPlayerController::FromSlot(pSlots[0]);
			if (first)
				ZM_NightfallAnnounceOutbreak("INFECTION HAS STARTED!!!",
					first->GetPlayerName(), "IS THE FIRST ZOMBIE");
		}
	}
}

CON_COMMAND_CHAT_FLAGS(zmrevive, "- Revive a player", ADMFLAG_GENERIC)
{
	// Silently return so the command is completely hidden
	if (!g_cvarZMEnable.Get())
		return;

	if (args.ArgC() < 2)
	{
		ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "Usage: !revive <name>");
		return;
	}

	if (g_ZMRoundState != EZMRoundState::POST_INFECTION)
	{
		ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "A round is not ongoing!");
		return;
	}

	int iNumClients = 0;
	int pSlots[MAX_PLAYERS];
	ETargetType nType;

	if (!g_playerManager->CanTargetPlayers(player, args[1], iNumClients, pSlots, NO_DEAD | NO_COUNTER_TERRORIST, nType))
		return;

	std::string strCommandPlayerName = player ? player->GetPlayerName() : CONSOLE_NAME;

	for (int i = 0; i < iNumClients; i++)
	{
		CCSPlayerController* pTarget = CCSPlayerController::FromSlot(pSlots[i]);
		CCSPlayerPawn* pPawn = (CCSPlayerPawn*)pTarget->GetPawn();

		if (!pPawn)
			continue;

		ZM_Cure(pTarget);
		ZM_StripAndGiveKnife(pPawn);

		if (iNumClients == 1)
			PrintSingleAdminAction(strCommandPlayerName, pTarget->GetPlayerName(), "revived", "", ZM_PREFIX);
	}
	if (iNumClients > 1)
		PrintMultiAdminAction(nType, strCommandPlayerName, "revived", "", ZM_PREFIX);
}

void ZMMotherZombiesCommand(CCSPlayerController* player)
{
	if (g_ZMRoundState == EZMRoundState::ROUND_START || g_MotherZombies.size() == 0)
	{
		ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "There are no mother zombies.");
		return;
	}

	bool first = true;
	std::string names = "";
	for (int i = g_MotherZombies.size() - 1; i >= 0; i--)
	{
		if (!g_MotherZombies[i].IsValid())
		{
			g_MotherZombies.erase(g_MotherZombies.begin() + i);
			continue;
		}

		CCSPlayerController* pMZ = CCSPlayerController::FromSlot(g_MotherZombies[i].GetPlayerSlot());
		if (!pMZ)
			continue;

		if (first)
		{
			names = pMZ->GetPlayerName();
			first = false;
		}
		else
		{
			names += ", ";
			names += pMZ->GetPlayerName();
		}
	}

	if (first)
		ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "There are no mother zombies.");
	else
		ClientPrint(player, HUD_PRINTTALK, ZM_PREFIX "Mother zombies: %s", names.c_str());
}

CON_COMMAND_CHAT(zmmotherzombies, "- Print the current mother zombies to chat")
{
	ZMMotherZombiesCommand(player);
}

CON_COMMAND_CHAT(zmmz, "- Print the current mother zombies to chat")
{
	ZMMotherZombiesCommand(player);
}

// Dedicated server control channel. Roles only control visibility here.
// The SQL plugin authorizes every action again before issuing commands.
static void NightfallAccountBridge(const CCommandContext& context,const CCommand& args)
{
    if (context.GetPlayerSlot().Get()!=-1 || !g_cvarZMEnable.Get() || !GetGlobals() || args.ArgC()!=4) return;
    const std::string action=args[1];
    const auto steam=std::strtoull(args[2],nullptr,10);
    const int value=atoi(args[3]);
    CCSPlayerController* target=nullptr;
    for(int i=0; i<GetGlobals()->maxClients; ++i)
    {
        auto* p=CCSPlayerController::FromSlot(i);
        if(p && p->IsConnected() && p->GetZEPlayer() && p->GetZEPlayer()->IsAuthenticated()
            && p->GetZEPlayer()->GetSteamId() && p->GetZEPlayer()->GetSteamId64()==steam) {target=p; break;}
    }
    if(action=="watch" && target)
    {
        const int slot=target->GetPlayerSlot();
        if(slot<0 || slot>=MAX_PLAYERS)return;
        auto* subject=value>=0 && value<GetGlobals()->maxClients?CCSPlayerController::FromSlot(value):nullptr;
        if(subject) g_observed[slot]=subject->GetHandle();
        else g_observed[slot]=CHandle<CCSPlayerController>();
    }
    else if(action=="role" && target)
    {
        const int slot=target->GetPlayerSlot();
        if(slot<0 || slot>=MAX_PLAYERS)return;
        if(g_menuRole[slot]==std::clamp(value,0,5))return;
        g_menuRole[slot]=std::clamp(value,0,5);
        if(g_ZMMenu[slot]==EZMMenu::Human || g_ZMMenu[slot]==EZMMenu::Zombie)ZM_NightfallRefresh(target);
    }
    else if(action=="round" && g_ZMRoundState==EZMRoundState::ROUND_START && value>=0 && value<=5)
    {
        g_queuedOutbreak=value;
        g_queuedTarget=target?steam:0;
    }
    else if(action=="infect" && g_ZMSpecialRound!=ZMSpecialRound::SWARM && target && g_ZMRoundState==EZMRoundState::POST_INFECTION &&
            target->m_iTeamNum()==CS_TEAM_CT && target->GetPlayerPawn() && target->GetPlayerPawn()->IsAlive())
        ZM_Infect(target,target,true);
}
static ConCommand s_NightfallAccountBridge("zmms_account_control",NightfallAccountBridge,
    "Nightfall server-side account integration",FCVAR_NONE);
