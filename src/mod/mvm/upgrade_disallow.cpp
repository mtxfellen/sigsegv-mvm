#include "mod.h"
#include "stub/tfplayer.h"
#include "stub/tfweaponbase.h"
#include "stub/tfentities.h"
#include "stub/upgrades.h"
#include "stub/gamerules.h"
#include "stub/tf_shareddefs.h"
#include "mod/mvm/extended_upgrades.h"
#include "stub/misc.h"
#include "util/translation.h"

namespace Mod::MvM::Upgrade_Disallow
{
	ConVar cvar_explode_on_ignite("sig_mvm_upgrade_allow_explode_on_ignite", "1", FCVAR_NOTIFY,
		"Should Explode on Ignite be enabled?");
	ConVar cvar_medigun_shield("sig_mvm_upgrade_allow_medigun_shield", "1", FCVAR_NOTIFY,
		"Should Projectile Shield be enabled?");
	ConVar cvar_burn_time("sig_mvm_upgrade_allow_burn_time", "1", FCVAR_NOTIFY,
		"Should Burn Time be enabled?");
	ConVar cvar_3rd_sentry_fire_rate("sig_mvm_upgrade_allow_3rd_sentry_fire_rate", "1", FCVAR_NOTIFY,
		"Should the 3rd tick of Sentry Firing Speed be allowed?");

	ConVar cvar_upgrade_over_cap("sig_mvm_upgrade_over_cap_exploit_fix", "0", FCVAR_NOTIFY,
		"Fix for upgrade over cap exploit (ghost upgrades).");

	inline bool UsingCustomUpgradesFile()
	{
		auto upgrades_path = TFGameRules()->GetCustomUpgradesFile();
		return !FStrEq(upgrades_path, "") && !FStrEq(upgrades_path, "scripts/items/mvm_upgrades.txt");
	}

	// https://github.com/ValveSoftware/source-sdk-2013/blob/20709ee/src/game/server/tf/player_vs_environment/tf_upgrades.cpp#L207
	DETOUR_DECL_MEMBER(void, CUpgrades_PlayerPurchasingUpgrade, CTFPlayer *pTFPlayer, int iItemSlot, int iUpgrade, bool bDowngrade, bool bFree, bool bRespec)
	{
		if (bRespec)
			return DETOUR_MEMBER_CALL(pTFPlayer, iItemSlot, iUpgrade, bDowngrade, bFree, bRespec);

		if (iUpgrade < 0 || iUpgrade >= CMannVsMachineUpgradeManager::Upgrades().Count())
			// Invalid upgrade index.
			return DETOUR_MEMBER_CALL(pTFPlayer, iItemSlot, iUpgrade, bDowngrade, bFree, bRespec);

		if (iUpgrade >= Mod::MvM::Extended_Upgrades::GetExtendedUpgradesStartIndex())
			// Don't care if this is an extended upgrade.
			return DETOUR_MEMBER_CALL(pTFPlayer, iItemSlot, iUpgrade, bDowngrade, bFree, bRespec);

		auto upgrade = reinterpret_cast<CUpgrades*>(this);
		auto entity = GetEconEntityAtLoadoutSlot(pTFPlayer, iItemSlot);
		if (entity && entity->GetItem())
		{
			auto attr_def = GetItemSchema()->GetAttributeDefinitionByName(upgrade->GetUpgradeAttributeName(iUpgrade));
			if (attr_def)
			{
				auto applied_attr = entity->GetItem()->GetAttributeList().GetAttributeByID(attr_def->GetIndex());
				if (applied_attr)
				{
					float increment = CMannVsMachineUpgradeManager::Upgrades()[iUpgrade].m_flIncrement;
					float defValue = attr_def->GetDefaultValue();

					// Fixes a bug where you can remove nerfs on an item that have the same attribute
					//  as an upgrade by buying one tick and then minusing two ticks.
					if (applied_attr->GetValue().m_Float > defValue && increment < 0)
						return;

					if (applied_attr->GetValue().m_Float < defValue && increment > 0)
						return;
				}
			}
		}

		if (!bDowngrade)
		{
			auto attrib_name = upgrade->GetUpgradeAttributeName(iUpgrade);
			DevMsg("Purchased upgrade \"%s\", slot %i.\n", attrib_name, iItemSlot);

			std::string deny_msg;

			if (!cvar_explode_on_ignite.GetBool() && FStrEq(attrib_name, "explode_on_ignite"))
				deny_msg = "Explode on ignite is not allowed on this server";

			else if (!cvar_medigun_shield.GetBool() && FStrEq(attrib_name, "generate rage on heal"))
				deny_msg = "Projectile shield is not allowed on this server";

			else if (!cvar_burn_time.GetBool() && FStrEq(attrib_name, "weapon burn time increased"))
				deny_msg = "Burn time bonus upgrade is broken. Buy another upgrade";

			else if (!cvar_3rd_sentry_fire_rate.GetBool() && FStrEq(attrib_name, "engy sentry fire rate increased") && !UsingCustomUpgradesFile())
			{
				float upgrade = 1.0f;
				CALL_ATTRIB_HOOK_FLOAT_ON_OTHER(pTFPlayer, upgrade, mult_sentry_firerate);

				if (abs(upgrade - 0.8f) < 0.01f)
					deny_msg = "3rd sentry fire rate bonus upgrade is broken. Buy another upgrade";
			}

			if (!deny_msg.empty())
			{
				gamehelpers->TextMsg(ENTINDEX(pTFPlayer), TEXTMSG_DEST_CENTER, TranslateText(pTFPlayer, deny_msg.c_str()));
				return;
			}
		}

		DETOUR_MEMBER_CALL(pTFPlayer, iItemSlot, iUpgrade, bDowngrade, bFree, bRespec);
	}

	// Clone of https://github.com/ValveSoftware/source-sdk-2013/blob/20709ee/src/game/shared/tf/tf_shareddefs.h#L2572
	inline bool BIsAttributeValueWithDeltaOverCap(float flCurAttributeValue, float flAttrDeltaValue, float flCap)
	{
		return AlmostEqual( flCurAttributeValue, flCap )
			|| ( flAttrDeltaValue > 0 && flCurAttributeValue >= flCap )
			|| ( flAttrDeltaValue < 0 && flCurAttributeValue <= flCap );
	}

	// https://github.com/ValveSoftware/source-sdk-2013/blob/20709ee/src/game/server/tf/player_vs_environment/tf_upgrades.cpp#L447
	#warning __gcc_regcall detours considered harmful!
	DETOUR_DECL_STATIC_CALL_CONVENTION(__gcc_regcall, attrib_definition_index_t, ApplyUpgrade_Default, const CMannVsMachineUpgrades& upgrade, CTFPlayer *pTFPlayer, CEconItemView *pEconItemView, int nCost, bool bDowngrade)
	{
		if (upgrade.m_iUIGroup == UIGROUP_UPGRADE_ATTACHED_TO_ITEM && cvar_upgrade_over_cap.GetBool())
		{
			const CEconItemAttributeDefinition *pAttrDef = GetItemSchema()->GetAttributeDefinitionByName(upgrade.m_szAttribute);
			if (!pAttrDef)
				return INVALID_ATTRIB_DEF_INDEX;

			float fDefaultValue = FLT_MAX;

			// If we're trying to attach to an item and we don't have an item to attach to, give up.
			if (!pEconItemView)
				return INVALID_ATTRIB_DEF_INDEX;

			FindAttribute<float>(pEconItemView->GetItemDefinition(), pAttrDef, &fDefaultValue);

			if (fDefaultValue != FLT_MAX && BIsAttributeValueWithDeltaOverCap(fDefaultValue, upgrade.m_flIncrement, upgrade.m_flCap))
				return INVALID_ATTRIB_DEF_INDEX;
		}

		return DETOUR_STATIC_CALL(upgrade, pTFPlayer, pEconItemView, nCost, bDowngrade);
	}

	class CMod : public IMod
	{
	public:
		CMod() : IMod("MvM:Upgrade_Disallow")
		{
			MOD_ADD_DETOUR_MEMBER(CUpgrades_PlayerPurchasingUpgrade, "CUpgrades::PlayerPurchasingUpgrade [clone]");
			MOD_ADD_DETOUR_STATIC(ApplyUpgrade_Default, "ApplyUpgrade_Default");
		}
	};
	CMod s_Mod;

	ConVar cvar_enable("sig_mvm_upgradedisallow", "0", FCVAR_NOTIFY,
		"Mod: Disallow buying certain upgrades.",
		[](IConVar *pConVar, const char *pOldValue, float flOldValue)
		{
			s_Mod.Toggle(static_cast<ConVar *>(pConVar)->GetBool());
		});
}
