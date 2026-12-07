// Included in player.cpp after solo_party.inc: the companions Ogden hires out in the campaign (solo_party.h).
namespace {

struct HirelingSlot {
	bool hired = false;
	// Fell in the dungeon. It stays behind until the owner is next in town, where it waits on its feet.
	bool down = false;
};
// Party slots 1 and 2, that is Players[1] and Players[2]. The companion itself (level, stats, gear) lives in Players.
std::array<HirelingSlot, hireling_rules::MaxHired> Hirelings;

bool HirelingSlotValid(int slot)
{
	return slot >= 1 && slot <= static_cast<int>(hireling_rules::MaxHired) && Players.size() == 3;
}

std::string_view HirelingClassName(HeroClass heroClass)
{
	switch (heroClass) {
	case HeroClass::Warrior: return "Warrior";
	case HeroClass::Rogue: return "Rogue";
	default: return "Sorcerer";
	}
}

const hireling_rules::Stats &HirelingShares(HeroClass heroClass)
{
	switch (heroClass) {
	case HeroClass::Warrior: return hireling_rules::WarriorShares;
	case HeroClass::Rogue: return hireling_rules::RogueShares;
	default: return hireling_rules::SorcererShares;
	}
}

hireling_rules::Stats BaseStats(const Player &player)
{
	return { player._pBaseStr, player._pBaseMag, player._pBaseDex, player._pBaseVit };
}

// One level, as NextPlrLevel gives the hero, without its sounds and panel updates.
void HirelingLevelUp(Player &companion)
{
	const uint8_t level = companion.getCharacterLevel() + 1;
	companion.setCharacterLevel(level);
	if (CalcStatDiff(companion) < 5)
		companion._pStatPts = CalcStatDiff(companion);
	else
		companion._pStatPts += 5;
	const ClassAttributes &attributes = companion.getClassAttributes();
	companion._pMaxHP += attributes.lvlLife;
	companion._pMaxHPBase += attributes.lvlLife;
	companion._pMaxMana += attributes.lvlMana;
	companion._pMaxManaBase += attributes.lvlMana;
	companion._pExperience = GetNextExperienceThresholdForLevel(level - 1);
}

// Spends the companion's stat points by its class's shares.
void SpendHirelingStatPoints(Player &companion)
{
	const ClassAttributes &attributes = companion.getClassAttributes();
	const hireling_rules::Stats base = BaseStats(companion);
	const hireling_rules::Stats start { attributes.baseStr, attributes.baseMag, attributes.baseDex, attributes.baseVit };
	hireling_rules::Stats gained {};
	hireling_rules::Stats room {};
	size_t i = 0;
	for (const CharacterAttribute attribute : enum_values<CharacterAttribute>()) {
		gained[i] = std::max(0, base[i] - start[i]);
		room[i] = std::max(0, companion.GetMaximumAttributeValue(attribute) - base[i]);
		++i;
	}
	const hireling_rules::Stats added = hireling_rules::AllocateStatPoints(HirelingShares(companion._pClass), gained, room, companion._pStatPts);
	ModifyPlrStr(companion, added[0]);
	ModifyPlrMag(companion, added[1]);
	ModifyPlrDex(companion, added[2]);
	ModifyPlrVit(companion, added[3]);
	companion._pStatPts -= added[0] + added[1] + added[2] + added[3];
}

// Levels the companion up to `level`, never past it. A fallen companion stays down.
void RaiseHireling(Player &companion, int level)
{
	if (companion.getCharacterLevel() >= level)
		return;
	const bool down = companion.hasNoLife();
	while (companion.getCharacterLevel() < level && !companion.isMaxCharacterLevel())
		HirelingLevelUp(companion);
	SpendHirelingStatPoints(companion);
	// A Sorcerer's Firebolt grows with her, so its mana cost and damage keep up deeper down.
	if (companion._pClass == HeroClass::Sorcerer) {
		uint8_t &firebolt = companion._pSplLvl[static_cast<size_t>(SpellID::Firebolt)];
		firebolt = std::max<uint8_t>(firebolt, static_cast<uint8_t>(std::min(15, 1 + companion.getCharacterLevel() / 3)));
	}
	if (down) {
		SetPlayerHitPoints(companion, 0);
	} else {
		SetPlayerHitPoints(companion, companion._pMaxHP);
		companion._pMana = companion._pMaxMana;
		companion._pManaBase = companion._pMaxManaBase;
	}
	CalcPlrInv(companion, companion.plractive);
}

enum class HirelingGear : uint8_t { Weapon, Shield, Body, Head };

bool HirelingGearFits(const ItemData &data, HeroClass heroClass, HirelingGear gear)
{
	switch (gear) {
	case HirelingGear::Weapon:
		switch (heroClass) {
		case HeroClass::Warrior: return IsAnyOf(data.itype, ItemType::Sword, ItemType::Mace) && data.iLoc == ILOC_ONEHAND;
		case HeroClass::Rogue: return data.itype == ItemType::Bow;
		default: return data.itype == ItemType::Staff;
		}
	case HirelingGear::Shield: return heroClass == HeroClass::Warrior && data.itype == ItemType::Shield;
	case HirelingGear::Body: return IsAnyOf(data.itype, ItemType::LightArmor, ItemType::MediumArmor, ItemType::HeavyArmor);
	case HirelingGear::Head: return data.itype == ItemType::Helm;
	}
	return false;
}

// The best plain base item of `gear` the companion can use at its level and stats: the most damage for a weapon, the
// most armour otherwise. IDI_NONE when there is none (a shield for anyone but a Warrior).
_item_indexes BestHirelingGear(const Player &companion, HirelingGear gear)
{
	std::vector<hireling_rules::GearCandidate> candidates;
	std::vector<_item_indexes> ids;
	for (size_t i = 0; i < AllItemsList.size(); ++i) {
		const ItemData &data = AllItemsList[i];
		// Plain base items that drop in the dungeon: no uniques, quest items, spell staves or starting gear.
		if (data.dropRate == 0 || data.iSpell != SpellID::Null || !IsAnyOf(data.iMiscId, IMISC_NONE, IMISC_STAFF)
		    || !IsItemAvailable(static_cast<int>(i)) || !HirelingGearFits(data, companion._pClass, gear))
			continue;
		ids.push_back(static_cast<_item_indexes>(i));
		candidates.push_back({ data.iMinMLvl, data.iMinStr, data.iMinMag, data.iMinDex,
		    gear == HirelingGear::Weapon ? data.iMinDam + data.iMaxDam : data.iMinAC });
	}
	const int best = hireling_rules::BestGear(candidates, companion.getCharacterLevel(), BaseStats(companion));
	return best < 0 ? IDI_NONE : ids[best];
}

void MakeHirelingItem(Item &item, _item_indexes id)
{
	InitializeItem(item, id);
	GenerateNewSeed(item);
	item._iIdentified = true;
}

// Weapon and armour for the companion's class and level. Gear it already has is mended; anything better replaces it.
void EquipHireling(Player &companion)
{
	constexpr std::array<std::pair<HirelingGear, inv_body_loc>, 4> Worn { {
	    { HirelingGear::Weapon, INVLOC_HAND_LEFT },
	    { HirelingGear::Shield, INVLOC_HAND_RIGHT },
	    { HirelingGear::Body, INVLOC_CHEST },
	    { HirelingGear::Head, INVLOC_HEAD },
	} };
	for (const auto &[gear, location] : Worn) {
		const _item_indexes best = BestHirelingGear(companion, gear);
		if (best == IDI_NONE)
			continue;
		Item &worn = companion.InvBody[location];
		if (!worn.isEmpty() && worn.IDidx == best)
			worn._iDurability = worn._iMaxDur;
		else
			MakeHirelingItem(worn, best);
	}
}

// Healing potions on the belt, and mana potions for the Sorcerer.
void FillHirelingBelt(Player &companion)
{
	const hireling_rules::BeltLoadout loadout = hireling_rules::BeltFor(companion._pClass == HeroClass::Sorcerer);
	for (Item &item : companion.SpdList)
		item.clear();
	int slot = 0;
	for (int i = 0; i < loadout.healing; ++i)
		MakeHirelingItem(companion.SpdList[slot++], IDI_HEAL);
	for (int i = 0; i < loadout.mana; ++i)
		MakeHirelingItem(companion.SpdList[slot++], IDI_MANA);
}

// Gear and potions. Their seeds come from the game's random sequence, as a shop's stock does, so no two items share one.
void OutfitHireling(Player &companion)
{
	EquipHireling(companion);
	FillHirelingBelt(companion);
}

// Puts the companion in `slot` on the owner's level beside the owner. False when there is no free tile nearby.
bool PlaceHireling(int slot)
{
	Player &companion = Players[slot];
	const Player &owner = PartyOwner(PartyIntents[slot - 1]);
	const Player &other = Players[slot == 1 ? 2 : 1];
	const Point center = owner.position.tile;
	for (int r = 1; r <= 4; ++r)
		for (int x = -r; x <= r; ++x)
			for (int y = -r; y <= r; ++y) {
				const Point tile = center + Displacement { x, y };
				if (tile == center || (other.plractive && other.isOnActiveLevel() && tile == other.position.tile)
				    || !InDungeonBounds(tile) || !PosOkPlayer(companion, tile))
					continue;
				companion.plrlevel = owner.plrlevel;
				companion.plrIsOnSetLevel = owner.plrIsOnSetLevel;
				companion.position.tile = tile;
				companion.position.future = tile;
				ClrPlrPath(companion);
				companion.destAction = ACTION_NONE;
				companion._pLvlChanging = false;
				companion.friendlyMode = true;
				// Now on the active level, the gear picks the companion's graphics.
				CalcPlrInv(companion, true);
				companion.plractive = true;
				InitPlayerGFX(companion);
				InitPlayer(companion, true);
				StartStand(companion, Direction::South);
				if (leveltype == DTYPE_TOWN) {
					PartyIntents[slot - 1].order = PartyOrder::Hold;
					PartyIntents[slot - 1].action = "waiting-in-town";
				}
				return true;
			}
	return false;
}

// In town a fallen companion is back on its feet, and every companion mends its gear, takes better gear its level now
// allows, and fills its belt.
void ReadyHirelingInTown(int slot)
{
	Player &companion = Players[slot];
	HirelingSlot &hireling = Hirelings[slot - 1];
	if (hireling.down || companion.hasNoLife()) {
		hireling.down = false;
		SetPlayerHitPoints(companion, companion._pMaxHP);
		companion._pMana = companion._pMaxMana;
		companion._pManaBase = companion._pMaxManaBase;
		companion._pInvincible = false;
		companion._pmode = PM_STAND;
	}
	OutfitHireling(companion);
}

// A new hireling of `heroClass` at `owner`'s level, in gear and with a full belt: the record both hiring paths fill.
void BuildHireling(const Player &owner, Player &companion, HeroClass heroClass)
{
	const uint32_t seed = GetLCGEngineState();
	// Starting-item creation owns a temporary cursor atlas, and CreatePlayer ends by reseeding the game's random sequence
	// with 0. Restore both afterward.
	FreeCursor();
	CreatePlayer(companion, heroClass);
	InitCursor();
	SetRndSeed(seed);
	CopyUtf8(companion._pName, HirelingClassName(heroClass), sizeof(companion._pName));
	// A companion carries its gear and potions, not the starting gold and spare weapons.
	for (Item &item : companion.InvList)
		item.clear();
	std::fill(std::begin(companion.InvGrid), std::end(companion.InvGrid), 0);
	companion._pNumInv = 0;
	companion._pGold = 0;
	companion.friendlyMode = true;
	RaiseHireling(companion, owner.getCharacterLevel());
	OutfitHireling(companion);
	CalcPlrInv(companion, false);
}

} // namespace

// After a level load (SpawnAwakenSoloParty): every hired companion that is up joins the owner. In town the fallen get up.
void PlaceHirelings()
{
	for (int slot = 1; slot <= static_cast<int>(hireling_rules::MaxHired); ++slot) {
		HirelingSlot &hireling = Hirelings[slot - 1];
		if (!hireling.hired)
			continue;
		if (Players[slot].hasNoLife())
			hireling.down = true;
		if (leveltype == DTYPE_TOWN)
			ReadyHirelingInTown(slot);
		else if (hireling.down)
			continue;
		PlaceHireling(slot);
	}
}

bool HirelingsEnabled()
{
	return !gbIsMultiplayer && !IsSurvivorsMode();
}

int HirelingPrice(const Player &owner)
{
	return hireling_rules::HirePrice(owner.getCharacterLevel());
}

bool IsHired(int slot)
{
	return HirelingsEnabled() && HirelingSlotValid(slot) && Hirelings[slot - 1].hired;
}

bool IsHirelingDown(int slot)
{
	if (!IsHired(slot))
		return false;
	const Player &companion = Players[slot];
	return Hirelings[slot - 1].down || companion.hasNoLife();
}

int HiredSlot(HeroClass heroClass)
{
	for (int slot = 1; slot <= static_cast<int>(hireling_rules::MaxHired); ++slot)
		if (IsHired(slot) && Players[slot]._pClass == heroClass)
			return slot;
	return 0;
}

HireResult HireCompanion(Player &owner, HeroClass heroClass)
{
	if (!HirelingsEnabled() || Players.size() != 3 || &owner != MyPlayer || leveltype != DTYPE_TOWN || owner.hasNoLife()
	    || std::find(HirelingClasses.begin(), HirelingClasses.end(), heroClass) == HirelingClasses.end())
		return HireResult::Unavailable;
	if (HiredSlot(heroClass) != 0)
		return HireResult::AlreadyHired;
	int slot = 0;
	for (int i = 1; i <= static_cast<int>(hireling_rules::MaxHired) && slot == 0; ++i)
		if (!IsHired(i))
			slot = i;
	if (slot == 0)
		return HireResult::PartyFull;
	const int price = HirelingPrice(owner);
	if (!PlayerCanAfford(price))
		return HireResult::NotEnoughGold;
	TakePlrsMoney(price);

	BuildHireling(owner, Players[slot], heroClass);
	Hirelings[slot - 1] = { .hired = true, .down = false };
	PartyIntents[slot - 1] = {};
	PlaceHireling(slot);
	return HireResult::Hired;
}

bool DismissCompanion(Player &owner, int slot)
{
	if (!IsHired(slot) || &PartyOwner(PartyIntents[slot - 1]) != &owner)
		return false;
	Player &companion = Players[slot];
	// As a player who leaves: off the map, out of the monsters' sights, its golem gone.
	if (companion.plractive && companion.isOnActiveLevel()) {
		FixPlrWalkTags(companion);
		RemoveEnemyReferences(companion);
		RemovePlrMissiles(companion);
	}
	companion = {};
	Hirelings[slot - 1] = {};
	PartyIntents[slot - 1] = {};
	return true;
}

void HirelingsFollowOwnerLevel(const Player &owner)
{
	for (int slot = 1; slot <= static_cast<int>(hireling_rules::MaxHired); ++slot)
		if (IsHired(slot) && &PartyOwner(PartyIntents[slot - 1]) == &owner)
			RaiseHireling(Players[slot], owner.getCharacterLevel());
}

void ClearHirelings()
{
	Hirelings = {};
	if (!gbIsMultiplayer && Players.size() == 3)
		for (int slot = 1; slot <= static_cast<int>(hireling_rules::MaxHired); ++slot)
			Players[slot] = {};
}

void RestoreHireling(int slot, bool down)
{
	if (!HirelingsEnabled() || !HirelingSlotValid(slot))
		return;
	Player &companion = Players[slot];
	companion.plractive = false;
	companion.friendlyMode = true;
	Hirelings[slot - 1] = { .hired = true, .down = down };
	if (down)
		SetPlayerHitPoints(companion, 0);
	// Never above the owner, and caught up if the owner levelled without it.
	RaiseHireling(companion, PartyOwner(PartyIntents[slot - 1]).getCharacterLevel());
}

namespace {
// Multiplayer hirelings (async_hirelings.h). The host runs these for every hireling in the room. The record is the
// Player in the slot the hireling holds; its orders live here, by hireling id, as a party slot's live in PartyIntents.
std::unordered_map<uint32_t, PartyIntent> NetPartyIntents;

uint32_t NetHirelingId(const Player &actor)
{
	for (const net::async::HostActor &entry : AsyncNetHostActors())
		if (entry.seated() && entry.slot == actor.getId())
			return entry.id;
	return 0;
}

int NetHireCost(const Player &owner, HeroClass /*heroClass*/)
{
	return HirelingPrice(owner);
}

bool NetHire(const Player &owner, Player &actor, HeroClass heroClass)
{
	if (std::find(HirelingClasses.begin(), HirelingClasses.end(), heroClass) == HirelingClasses.end())
		return false;
	// Ids start again in a new room: forget orders of hirelings that are gone, so the new one starts fresh.
	std::erase_if(NetPartyIntents, [](const auto &intent) {
		const auto actors = AsyncNetHostActors();
		return std::none_of(actors.begin(), actors.end(), [&](const net::async::HostActor &entry) { return entry.id == intent.first; });
	});
	BuildHireling(owner, actor, heroClass);
	return true;
}

void NetDismiss(const Player & /*owner*/, Player &actor)
{
	NetPartyIntents.erase(NetHirelingId(actor));
}

bool NetOrder(const Player & /*owner*/, Player &actor, net::async::HirelingOrder order, int target, Point tile)
{
	const uint32_t id = NetHirelingId(actor);
	if (id == 0)
		return false;
	PartyIntent &intent = NetPartyIntents[id];
	if (!ApplyPartyOrder(actor, intent, static_cast<PartyOrder>(order), target, tile))
		return false;
	intent.castNotice.Rearm();
	return true;
}

void NetDrive(Player &actor, const net::async::HostActor &entry)
{
	DrivePartyActor(actor, NetPartyIntents[entry.id]);
}

// Declared in solo_party.inc.
const PartyIntent *PartyIntentOf(const Player &actor)
{
	if (!gbIsMultiplayer)
		return IsAwakenSoloCompanion(actor) ? &PartyIntents[actor.getId() - 1] : nullptr;
	const auto it = NetPartyIntents.find(NetHirelingId(actor));
	return it != NetPartyIntents.end() ? &it->second : nullptr;
}

// ReadyHirelingInTown and HirelingsFollowOwnerLevel for one multiplayer hireling.
void NetCatchUp(const Player &owner, Player &actor, bool inTown)
{
	RaiseHireling(actor, owner.getCharacterLevel());
	if (!inTown)
		return;
	// hasNoLife() is always false in town, so test the life and mode directly.
	if ((actor._pHitPoints >> 6) <= 0 || actor._pmode == PM_DEATH) {
		SetPlayerHitPoints(actor, actor._pMaxHP);
		actor._pMana = actor._pMaxMana;
		actor._pManaBase = actor._pMaxManaBase;
		actor._pInvincible = false;
		actor._pmode = PM_STAND;
	}
	OutfitHireling(actor);
	CalcPlrInv(actor, false);
}
} // namespace

void RegisterHirelingNetHooks()
{
	SetAsyncHirelingHooks({
	    .hireCost = NetHireCost,
	    .hire = NetHire,
	    .dismiss = NetDismiss,
	    .order = NetOrder,
	    .drive = NetDrive,
	    .catchUp = NetCatchUp,
	});
}

#ifdef DAMNATION_DEBUG_BRIDGE
std::string AwakenNetHirelingsDebug(std::string_view command)
{
	if (!gbIsMultiplayer || !AsyncNetIsAuthority())
		return R"({"ok":false,"error":"the host of a multiplayer room required"})";
	const auto words = PartyWords(command);
	int slot = 0;
	int percent = 0;
	if (words.size() == 3 && words[0] == "life" && PartyNumber(words[1], slot) && PartyNumber(words[2], percent)) {
		if (slot < 0 || slot >= MAX_PLRS || !AsyncNetIsHostActorSlot(static_cast<uint8_t>(slot)) || percent < 1 || percent > 100
		    || !Players[slot].plractive || Players[slot].hasNoLife())
			return R"({"ok":false,"error":"usage: life SLOT PERCENT, on a living hireling"})";
		const int life = SetPartyLifePercent(Players[slot], percent);
		return std::format(R"({{"ok":true,"slot":{},"hp":{},"maxhp":{}}})", slot, life >> 6, Players[slot]._pMaxHP >> 6);
	}
	if (words.size() == 1 && words[0] == "intents") {
		std::string out = R"({"ok":true,"hirelings":[)";
		bool first = true;
		for (const net::async::HostActor &entry : AsyncNetHostActors()) {
			if (!entry.seated())
				continue;
			const Player &actor = Players[entry.slot];
			const auto found = NetPartyIntents.find(entry.id);
			const PartyIntent intent = found != NetPartyIntents.end() ? found->second : PartyIntent {};
			int healing = 0;
			for (const Item &item : actor.SpdList)
				healing += !item.isEmpty() && IsAnyOf(item._iMiscId, IMISC_HEAL, IMISC_FULLHEAL, IMISC_REJUV, IMISC_FULLREJUV) ? 1 : 0;
			const PartyTally tally = PartyTallies[entry.slot];
			out += std::format(R"({}{{"slot":{},"owner":{},"class":"{}","level":{},"hp":{},"maxhp":{},"order":"{}","action":"{}","reflex":"{}","target":{},"healingPotions":{},"kills":{},"damage":{},"drinks":{}}})",
			    first ? "" : ",", entry.slot, PartyOwnerOf(actor).getId(), PartyClassName(actor), actor.plrlevel, actor._pHitPoints >> 6, actor._pMaxHP >> 6,
			    PartyOrderName(intent.order), intent.action, party_tactics::ReflexName(intent.reflex), intent.target, healing, tally.kills, tally.damage >> 6, tally.drinks);
			first = false;
		}
		return out + "]}";
	}
	if (words.size() == 2 && words[0] == "tally" && words[1] == "reset") {
		PartyTallies = {};
		return R"({"ok":true})";
	}
	return R"({"ok":false,"error":"usage: intents | life SLOT PERCENT | tally reset"})";
}
#endif
