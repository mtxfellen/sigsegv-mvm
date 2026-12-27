#ifdef SE_IS_TF2
#include "mod.h"
#include "stub/tfweaponbase.h"
#include "stub/objects.h"

namespace Mod::Etc::Compensate_Attack_Time
{
	// https://github.com/ValveSoftware/source-sdk-2013/blob/20709ee/src/game/shared/tf/tf_weaponbase_gun.cpp#L77
	DETOUR_DECL_MEMBER(void, CTFWeaponBaseGun_PrimaryAttack)
	{
		auto weapon = reinterpret_cast<CTFWeaponBaseGun *>(this);

		float current_attack = weapon->m_flNextPrimaryAttack;
		float delta_attack = gpGlobals->curtime - current_attack;

		DETOUR_MEMBER_CALL();

		float flFireDelay = weapon->m_flNextPrimaryAttack - gpGlobals->curtime;

		if (delta_attack >= 0.f && delta_attack <= gpGlobals->interval_per_tick)
			weapon->m_flNextPrimaryAttack = current_attack + flFireDelay;
	}

	// https://github.com/ValveSoftware/source-sdk-2013/blob/20709ee/src/game/server/tf/tf_obj_sentrygun.cpp#L1225
	DETOUR_DECL_MEMBER(void, CObjectSentrygun_Attack)
	{
		// This pretty much doesn't matter for sentries since they only update at most every third tick interval.
		//  sig_etc_compensate_attack_time_sentries needs to be set for this to have a meaningful impact.
		auto sentry = reinterpret_cast<CObjectSentrygun *>(this);

		float current_attack = sentry->m_flNextAttack;
		float delta_attack = gpGlobals->curtime - current_attack;

		DETOUR_MEMBER_CALL();

		float fire_interval = sentry->m_flNextAttack - gpGlobals->curtime;

		if (delta_attack >= 0.f && delta_attack <= gpGlobals->interval_per_tick)
			sentry->m_flNextAttack = current_attack + fire_interval;
	}

	ConVar cvar_fast_sentry_updates("sig_etc_compensate_attack_time_sentries", "1", FCVAR_NOTIFY,
		"Fast update sentries to allow more effective attack time compensation.");
	constexpr float SENTRY_THINK_DELAY = 0.05f;

	// https://github.com/ValveSoftware/source-sdk-2013/blob/20709ee/src/game/server/tf/tf_obj_sentrygun.cpp#L270
	DETOUR_DECL_MEMBER(void, CObjectSentrygun_SentryThink)
	{
		DETOUR_MEMBER_CALL();
		if (!cvar_fast_sentry_updates.GetBool())
			return;

		auto sentry = reinterpret_cast<CObjectSentrygun*>(this);
		sentry->ThinkSet(&CObjectSentrygun::SentryThink, gpGlobals->curtime, "SentrygunContext");
	}

	// https://github.com/ValveSoftware/source-sdk-2013/blob/20709ee/src/game/server/tf/tf_obj_sentrygun.cpp#L1821
	DETOUR_DECL_MEMBER(bool, CObjectSentrygun_MoveTurret)
	{
		if (!cvar_fast_sentry_updates.GetBool())
			return DETOUR_MEMBER_CALL();

		auto sentry = reinterpret_cast<CObjectSentrygun*>(this);
		return sentry->MoveTurretFastUpdate();
	}

	class CMod : public IMod
	{
	public:
		CMod() : IMod("Etc:Compensate_Attack_Time")
		{
			// We want these to run last to ensure we get the final value for m_flNextPrimaryAttack.
			MOD_ADD_DETOUR_MEMBER_PRIORITY(CTFWeaponBaseGun_PrimaryAttack, "CTFWeaponBaseGun::PrimaryAttack", LOWEST);
			MOD_ADD_DETOUR_MEMBER_PRIORITY(CObjectSentrygun_Attack, "CObjectSentrygun::Attack", LOWEST);

			MOD_ADD_DETOUR_MEMBER(CObjectSentrygun_SentryThink, "CObjectSentrygun::SentryThink");
			MOD_ADD_DETOUR_MEMBER(CObjectSentrygun_MoveTurret, "CObjectSentrygun::MoveTurret");
		}
	};
	CMod s_Mod;

	ConVar cvar_enable("sig_etc_compensate_attack_time", "0", FCVAR_NOTIFY,
		"Etc: Modify the primary attack time interval to prevent incorrect rounding up of the attack interval.",
		[](IConVar *pConVar, const char *pOldValue, float flOldValue)
		{
			s_Mod.Toggle(static_cast<ConVar *>(pConVar)->GetBool());
		});
}
#endif
