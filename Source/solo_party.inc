// Included in player.cpp, beside the native walk, attack and spell animation routines.
namespace {
// How Awaken chose to carry out the current serial: walk to a tile, engage an enemy, or stand.
struct PartyStep {
	std::string_view kind;
	Point tile;
	int monster = -1;
	int serial = -1;
	bool done = true;
	// Game ticks (GameLogicTicks) at which the step was accepted and ended; no end while it runs.
	uint32_t startTick = 0;
	std::optional<uint32_t> endTick;
	// Why it ended: "arrived", "target-gone", or one it could not carry out ("no-path", "no-shot", "cannot-cast"), so
	// Awaken does not send it again; "released" when Awaken went away. Empty while it runs.
	std::string_view ended;
};
struct PartyIntent {
	PartyOrder order = PartyOrder::Follow;
	int target = -1;
	int focus = -1;
	uint32_t focusSeed = 0;
	std::optional<Point> tile;
	int serial = 0;
	int walks = 0;
	int releases = 0;
	std::string_view action = "idle";
	PartyStep step;
	// The menu the last `state` offered, so a step taken from it is accepted even when the world moved on meanwhile.
	party_steps::OfferedSteps offered;
	// "Sorcerer: out of mana." once each time it happens, not on every attempt.
	party_steps::CastNotice castNotice;
	party_tactics::ReflexMemory reflexes;
	// The reflex in charge (retreat, recover): it preempts the order and any Awaken step. None otherwise.
	party_tactics::Reflex reflex = party_tactics::Reflex::None;
	// The last potion it drank, which `party state` shows for a moment.
	party_tactics::Reflex drink = party_tactics::Reflex::None;
	// Far from the hero and not getting closer since this game tick, at this distance: a stuck companion catches up.
	std::optional<uint32_t> strandedAt;
	int strandedDistance = 0;
};
std::array<PartyIntent, 2> PartyIntents;

// The hero a companion belongs to. In single player that is always the local hero; multiplayer hirelings say whose
// they are here.
const Player &PartyOwner(const PartyIntent & /*intent*/)
{
	return *MyPlayer;
}

// The hero `actor` fights for: the local hero in single player, the owner of a multiplayer hireling (async_hirelings.h).
const Player &PartyOwnerOf(const Player &actor)
{
	for (const net::async::HostActor &entry : AsyncNetHostActors())
		if (entry.slot == actor.getId())
			return Players[entry.owner];
	return *MyPlayer;
}

// The companion's name, which is its class: Warrior, Rogue or Sorcerer.
std::string_view PartyName(int slot)
{
	return Players[slot]._pName;
}

// The party slot holding the companion called `name` (lower case: "warrior", "rogue", "sorcerer"), or 0.
int PartySlotNamed(std::string_view name)
{
	for (int slot = 1; slot < 3; ++slot) {
		const std::string_view own = PartyName(slot);
		if (own.size() == name.size() && std::equal(own.begin(), own.end(), name.begin(), [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == b; }))
			return slot;
	}
	return 0;
}

// The companion's name in lower case, as the bridges and voice orders use it.
std::string PartyRole(int slot)
{
	std::string role(PartyName(slot));
	for (char &c : role)
		c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return role;
}

// The first slot with a companion in it, for orders that name nobody. Slot 1 when neither has one.
int FirstPartySlot()
{
	return !Players[1].plractive && Players[2].plractive ? 2 : 1;
}

// Who unnamed voice and chat orders go to: the companion last named in one, or whose dialog was opened.
int PartyAddressee = 0;
// Who Ctrl+click orders go to. Only the player Ctrl+clicking a companion changes it; no order does.
int ClickAddressee = 1;
std::optional<uint32_t> LastListeningPulse;
bool NativeListening = false;
// The last order's acknowledgement mark: an enemy, or a tile.
struct PartyMark {
	Point tile;
	int monster = -1;
	PartyOrder order = PartyOrder::Follow;
	uint32_t at = 0;
};
std::optional<PartyMark> LastPartyMark;
uint32_t PartyNow()
{
	return static_cast<uint32_t>(SDL_GetTicks());
}

uint32_t PartyTps()
{
	return sgGameInitInfo.nTickRate != 0 ? static_cast<uint32_t>(sgGameInitInfo.nTickRate) : party_steps::DefaultTps;
}

// The game clock and place `party state` reports (protocol 5).
party_steps::PartyClock PartyClockNow()
{
	return party_steps::PartyClock {
		.tick = GameLogicTicks,
		.tps = static_cast<int>(PartyTps()),
		.level = currlevel,
		.setLevel = setlevel,
	};
}

// Potions on a companion's belt that restore life (`life`) or mana; rejuvenation counts for both.
int PartyBeltPotions(const Player &actor, bool life)
{
	int count = 0;
	for (const Item &item : actor.SpdList)
		if (!item.isEmpty()
		    && (life ? IsAnyOf(item._iMiscId, IMISC_HEAL, IMISC_FULLHEAL, IMISC_REJUV, IMISC_FULLREJUV)
		             : IsAnyOf(item._iMiscId, IMISC_MANA, IMISC_FULLMANA, IMISC_REJUV, IMISC_FULLREJUV)))
			++count;
	return count;
}

// The Rogue shoots, the Sorcerer casts Firebolt, and every other class (the Warrior) fights hand to hand.
bool PartyMelee(const Player &actor)
{
	return IsNoneOf(actor._pClass, HeroClass::Rogue, HeroClass::Sorcerer);
}

int PartyRange(const Player &actor)
{
	return PartyMelee(actor) ? 1 : actor._pClass == HeroClass::Rogue ? 5 : 8;
}

bool AwakenDrives(const PartyIntent &intent)
{
	return party_steps::StepActive(intent.step.done, intent.step.serial, intent.serial, intent.step.startTick, GameLogicTicks, PartyTps());
}

void EndPartyStep(PartyStep &step, std::string_view why)
{
	step.done = true;
	step.ended = why;
	step.endTick = GameLogicTicks;
}

std::string_view PartyOrderName(PartyOrder order)
{
	switch (order) {
	case PartyOrder::Follow: return "follow";
	case PartyOrder::Aim: return "aim";
	case PartyOrder::Hold: return "hold";
	case PartyOrder::Fire: return "fire";
	case PartyOrder::Focus: return "attack";
	case PartyOrder::Move: return "move";
	case PartyOrder::Guard: return "guard";
	}
	return "follow";
}

bool PartyEnemy(int id)
{
	if (id < 0 || id >= static_cast<int>(MaxMonsters))
		return false;
	const auto &m = Monsters[id];
	return !m.isInvalid && !m.hasNoLife() && !CanTalkToMonst(m);
}

void CountAwakenSoloRelease(const Player &actor)
{
	if (gbIsMultiplayer || Players.size() != 3 || &actor == MyPlayer)
		return;
	auto &intent = PartyIntents[actor.getId() - 1];
	++intent.releases;
	if (intent.order == PartyOrder::Fire) {
		intent.order = PartyOrder::Hold;
		intent.action = "shot-released";
	}
}

bool PartyLane(const Player &actor, Point from, Point to)
{
	if (!LineClearMissile(from, to))
		return false;
	// Reject any allied occupied or reserved tile touching the projected corridor.
	const int dx = to.x - from.x;
	const int dy = to.y - from.y;
	const int length2 = dx * dx + dy * dy;
	if (length2 == 0)
		return false;
	for (const auto &ally : Players) {
		if (&actor == &ally || !ally.plractive || !ally.isOnActiveLevel() || ally.hasNoLife())
			continue;
		for (const Point p : { ally.position.tile, ally.position.future }) {
			const int x = p.x - from.x;
			const int y = p.y - from.y;
			const int along = x * dx + y * dy;
			const int cross = x * dy - y * dx;
			if (0 < along && along <= length2 && cross * cross <= length2)
				return false;
		}
	}
	return true;
}

bool PartyFocusLane(const Player &actor, Point from, Point to, int target)
{
	if (!PartyLane(actor, from, to))
		return false;
	const int dx = to.x - from.x;
	const int dy = to.y - from.y;
	const int length2 = dx * dx + dy * dy;
	for (size_t i = 0; i < ActiveMonsterCount; ++i) {
		const int id = ActiveMonsters[i];
		const auto &m = Monsters[id];
		if (id == target || m.hasNoLife() || m.isInvalid)
			continue;
		for (Point p : { m.position.tile, m.position.future }) {
			const int x = p.x - from.x;
			const int y = p.y - from.y;
			const int along = x * dx + y * dy;
			const int cross = x * dy - y * dx;
			if ((p == to || (along > 0 && along < length2 && 4 * cross * cross <= length2)))
				return false;
		}
	}
	return true;
}

bool PartyAttackValid(const Player &actor, int id, bool focused = false)
{
	if (!PartyEnemy(id))
		return false;
	const auto &target = Monsters[id];
	const Point from = actor.position.tile;
	// Hand to hand: next to where it stands, where a swing lands (DoAttack).
	if (PartyMelee(actor))
		return from.WalkingDistance(target.position.tile) <= 1;
	const Point to = target.position.future;
	return from.WalkingDistance(to) <= PartyRange(actor)
	    && (focused ? PartyFocusLane(actor, from, to, id) : PartyLane(actor, from, to));
}

// Whether the companion can walk to `tile` from where it is: the path search PartyWalk's MakePlrPath runs.
bool PartyReachable(const Player &actor, Point tile)
{
	if (actor.position.future == tile)
		return true;
	int8_t path[MaxPathLengthPlayer];
	return FindPath(CanStep, [&actor](Point position) { return PosOkPlayer(actor, position); }, actor.position.future, tile, path, MaxPathLengthPlayer) != 0;
}

bool PartyWalk(Player &actor, Point tile, PartyIntent &intent)
{
	if (!PosOkPlayer(actor, tile))
		return false;
	MakePlrPath(actor, tile, true);
	if (actor.walkpath[0] == WALK_NONE)
		return false;
	++intent.walks;
	intent.action = "walk";
	return true;
}

// Drinks the plainest potion on the belt that restores life (or mana), rejuvenation last. False with none.
bool PartyDrink(Player &actor, PartyIntent &intent, bool life)
{
	static constexpr std::array LifeFirst { IMISC_HEAL, IMISC_FULLHEAL, IMISC_REJUV, IMISC_FULLREJUV };
	static constexpr std::array ManaFirst { IMISC_MANA, IMISC_FULLMANA, IMISC_REJUV, IMISC_FULLREJUV };
	for (const item_misc_id potion : life ? LifeFirst : ManaFirst)
		for (size_t i = 0; i < std::size(actor.SpdList); ++i) {
			if (actor.SpdList[i].isEmpty() || actor.SpdList[i]._iMiscId != potion)
				continue;
			UseItem(actor, potion, SpellID::Invalid, 0);
			actor.RemoveSpdBarItem(static_cast<int>(i));
#ifdef DAMNATION_DEBUG_BRIDGE
			TallyAwakenSoloPartyDrink(actor);
#endif
			intent.reflexes.Drank(GameLogicTicks);
			intent.drink = life ? party_tactics::Reflex::DrinkHealing : party_tactics::Reflex::DrinkMana;
			return true;
		}
	return false;
}

bool PreparePartyFirebolt(Player &actor, PartyIntent &intent)
{
	auto status = CheckSpell(actor, SpellID::Firebolt, SpellType::Spell, true);
	if (status == SpellCheckResult::Fail_NoMana && PartyDrink(actor, intent, false))
		status = CheckSpell(actor, SpellID::Firebolt, SpellType::Spell, true);
	const bool tell = intent.castNotice.Report(static_cast<int>(status), PartyNow());
	if (status == SpellCheckResult::Success)
		return true;
	if (tell && intent.order != PartyOrder::Follow) {
		EventPlrMsg(status == SpellCheckResult::Fail_NoMana
		        ? "Sorcerer: out of mana."
		        : "Sorcerer: Firebolt unavailable.");
	}
	intent.action = "cannot-cast";
	return false;
}

// Whether the companion can attack now, as PartyAttack would: the Rogue and the Warrior always can, the Sorcerer needs
// the mana for a Firebolt or a mana potion on her belt to drink first.
bool PartyCanShoot(const Player &actor)
{
	if (actor._pClass != HeroClass::Sorcerer)
		return true;
	const SpellCheckResult status = CheckSpell(actor, SpellID::Firebolt, SpellType::Spell, true);
	if (status != SpellCheckResult::Fail_NoMana)
		return status == SpellCheckResult::Success;
	return std::any_of(std::begin(actor.SpdList), std::end(actor.SpdList), [](const Item &item) {
		return !item.isEmpty() && IsAnyOf(item._iMiscId, IMISC_MANA, IMISC_FULLMANA);
	});
}

bool PartyAttack(Player &actor, PartyIntent &intent, int target)
{
	const Point from = actor.position.tile;
	const Point to = Monsters[target].position.future;
	intent.target = target;
	// It fought back: the next time an enemy reaches it, it may step back again.
	intent.reflexes.retreated = false;
	if (PartyMelee(actor)) {
		StartAttack(actor, GetDirection(from, Monsters[target].position.tile), false);
		intent.action = "strike";
		return true;
	}
	if (actor._pClass == HeroClass::Rogue) {
		StartRangeAttack(actor, GetDirection(from, to), to.x, to.y, false);
		intent.action = "draw-bow";
		return true;
	}
	if (!PreparePartyFirebolt(actor, intent))
		return false;
	actor.queuedSpell.spellType = SpellType::Spell;
	actor.queuedSpell.spellId = SpellID::Firebolt;
	StartSpell(actor, GetDirection(from, to), to.x, to.y);
	intent.action = "cast-firebolt";
	return true;
}

// Whom monster `m` is attacking: the hero, a companion, or neither (still coming, or fighting other monsters).
party_tactics::Threat PartyThreat(const Monster &m, const Player &owner)
{
	if ((m.flags & (MFLAG_TARGETS_MONSTER | MFLAG_NO_ENEMY)) != 0 || m.enemy >= Players.size())
		return party_tactics::Threat::Other;
	const Player &victim = Players[m.enemy];
	if (!victim.plractive || victim.hasNoLife()
	    || (m.position.tile.WalkingDistance(victim.position.tile) > 2
	        && IsNoneOf(m.mode, MonsterMode::MeleeAttack, MonsterMode::SpecialMeleeAttack, MonsterMode::RangedAttack, MonsterMode::SpecialRangedAttack, MonsterMode::Charge)))
		return party_tactics::Threat::Other;
	return &victim == &owner ? party_tactics::Threat::Hero : party_tactics::Threat::Companion;
}

// The orders of `actor` when it is a companion or hireling: PartyIntents for a single-player companion, by hireling id for
// a multiplayer one (hirelings.inc). Null for anyone else.
const PartyIntent *PartyIntentOf(const Player &actor);

// Damage already on its way to monster `id`, in hit point units: party arrows and bolts about to land, a companion's
// shot being drawn at it, the hero's swing at it.
// ponytail: a weapon's average damage, no to-hit roll or resistances; good enough to skip a monster about to fall.
int PartyIncoming(int id, const Player &hero)
{
	const Monster &m = Monsters[id];
	const auto weapon = [](const Player &p) { return ((p._pIMinDam + p._pIMaxDam) / 2) << 6; };
	int incoming = 0;
	for (const Missile &missile : Missiles) {
		if (missile._micaster != TARGET_MONSTERS || missile._misource < 0 || missile._misource >= static_cast<int>(Players.size())
		    || missile.position.tile.WalkingDistance(m.position.tile) > 2)
			continue;
		incoming += missile._midam > 0 ? missile._midam << 6 : weapon(Players[missile._misource]);
	}
	for (const Player &member : Players) {
		const PartyIntent *intent = PartyIntentOf(member);
		if (intent != nullptr && intent->target == id && member.plractive && IsAnyOf(member._pmode, PM_RATTACK, PM_SPELL, PM_ATTACK))
			incoming += member._pClass == HeroClass::Sorcerer ? ((member._pMagic >> 3) + 6) << 6 : weapon(member);
	}
	if (hero._pmode == PM_ATTACK && hero.position.tile + hero._pdir == m.position.tile)
		incoming += weapon(hero) + (hero._pDamageMod << 6);
	return incoming;
}

// Walking distance from `tile` to the nearest live enemy (99 with none on the level).
int PartyEnemyDistance(Point tile)
{
	int nearest = 99;
	for (size_t i = 0; i < ActiveMonsterCount; ++i) {
		const int id = ActiveMonsters[i];
		if (PartyEnemy(id) && !Monsters[id].isPlayerMinion())
			nearest = std::min({ nearest, tile.WalkingDistance(Monsters[id].position.tile), tile.WalkingDistance(Monsters[id].position.future) });
	}
	return nearest;
}

// The enemy to fight (party_tactics::PickTarget) among those the companion can see, within 12 of `around` and `reach` of
// the hero: one it can hit from where it stands first, and among those the hero's attackers, then a companion's, then
// the nearest; never one about to fall to hits on their way when it would cost a Sorcerer mana. With none in reach it
// goes for the hero's attackers first. A melee companion sticks with the enemy it is fighting.
int PartyTarget(const Player &actor, const PartyIntent &intent, Point around, int reach)
{
	if (leveltype == DTYPE_TOWN)
		return -1;
	const Point from = actor.position.tile;
	const Player &owner = PartyOwnerOf(actor);
	const Point hero = owner.position.tile;
	std::vector<party_tactics::TargetOption> options;
	for (size_t i = 0; i < ActiveMonsterCount; ++i) {
		const int id = ActiveMonsters[i];
		const Monster &m = Monsters[id];
		const Point tile = m.position.tile;
		const int distance = around.WalkingDistance(tile);
		if (distance >= 12 || !PartyEnemy(id) || m.isPlayerMinion() || hero.WalkingDistance(tile) > reach || !LineClearMissile(from, tile))
			continue;
		const bool fighting = PartyMelee(actor) && id == intent.target;
		options.push_back({ .id = id, .threat = PartyThreat(m, owner), .distance = fighting ? distance - 2 : distance, .attackable = PartyAttackValid(actor, id),
		    .dying = party_tactics::AboutToDie(m.hitPoints, PartyIncoming(id, owner)) });
	}
	return party_tactics::PickTarget(options, actor._pClass == HeroClass::Sorcerer);
}

// Up to `count` tiles within three steps of the companion that open a clear shot at `target`, nearest first.
std::vector<Point> PartyFlankTiles(const Player &actor, int target, bool focused, size_t count)
{
	std::vector<Point> tiles;
	const Point from = actor.position.tile;
	const Point owner = PartyOwnerOf(actor).position.tile;
	const Point to = Monsters[target].position.future;
	for (int rad = 1; rad <= 3 && tiles.size() < count; ++rad)
		for (int x = -rad; x <= rad && tiles.size() < count; ++x)
			for (int y = -rad; y <= rad && tiles.size() < count; ++y) {
				const Point next = from + Displacement { x, y };
				if (std::max(std::abs(x), std::abs(y)) == rad && InDungeonBounds(next) && next.WalkingDistance(owner) <= 6
				    && next.WalkingDistance(to) <= PartyRange(actor) && PosOkPlayer(actor, next)
				    && (focused ? PartyFocusLane(actor, next, to, target) : PartyLane(actor, next, to)))
					tiles.push_back(next);
			}
	return tiles;
}

// The tile in range of `target` with a clear shot that is nearest the companion, however far it is.
std::optional<Point> PartyApproachTile(const Player &actor, int target, bool focused)
{
	const Point from = actor.position.tile;
	const Point to = Monsters[target].position.future;
	std::optional<Point> best;
	for (int rad = 1; rad <= PartyRange(actor); ++rad)
		for (int x = -rad; x <= rad; ++x)
			for (int y = -rad; y <= rad; ++y) {
				const Point next = to + Displacement { x, y };
				if (std::max(std::abs(x), std::abs(y)) != rad || !InDungeonBounds(next)
				    || (best && from.WalkingDistance(next) >= from.WalkingDistance(*best)) || !PosOkPlayer(actor, next))
					continue;
				if (focused ? PartyFocusLane(actor, next, to, target) : PartyLane(actor, next, to))
					best = next;
			}
	return best;
}

// The tiles in range of `target` with a clear shot, nearest the companion first, however far they are.
std::vector<Point> PartyApproachTiles(const Player &actor, int target, bool focused)
{
	const Point from = actor.position.tile;
	const Point to = Monsters[target].position.future;
	std::vector<Point> tiles;
	for (int rad = 1; rad <= PartyRange(actor); ++rad)
		for (int x = -rad; x <= rad; ++x)
			for (int y = -rad; y <= rad; ++y) {
				const Point next = to + Displacement { x, y };
				if (std::max(std::abs(x), std::abs(y)) == rad && InDungeonBounds(next) && PosOkPlayer(actor, next)
				    && (focused ? PartyFocusLane(actor, next, to, target) : PartyLane(actor, next, to)))
					tiles.push_back(next);
			}
	std::stable_sort(tiles.begin(), tiles.end(), [from](Point a, Point b) { return from.WalkingDistance(a) < from.WalkingDistance(b); });
	return tiles;
}

// The free tiles exactly `radius` steps from `center` (the tile itself for radius 0).
std::vector<Point> PartyFreeTiles(const Player &actor, Point center, int radius)
{
	std::vector<Point> tiles;
	for (int x = -radius; x <= radius; ++x)
		for (int y = -radius; y <= radius; ++y) {
			const Point next = center + Displacement { x, y };
			if (next.WalkingDistance(center) == radius && PosOkPlayer(actor, next))
				tiles.push_back(next);
		}
	return tiles;
}

// Starts a walk to the first reachable tile exactly `radius` steps from `center`.
bool PartyWalkNear(Player &actor, Point center, int radius, PartyIntent &intent)
{
	for (int x = -radius; x <= radius; ++x)
		for (int y = -radius; y <= radius; ++y) {
			const Point next = center + Displacement { x, y };
			if (next.WalkingDistance(center) == radius && next != actor.position.tile && PartyWalk(actor, next, intent))
				return true;
		}
	return false;
}

// Where a guard stands to block: next to the hero, on the side the threat comes from.
std::optional<Point> PartyBlockTile(const Player &actor, int threat)
{
	const Point owner = PartyOwnerOf(actor).position.tile;
	const Point block = owner + GetDirection(owner, Monsters[threat].position.tile);
	if (block == actor.position.tile || !PosOkPlayer(actor, block))
		return std::nullopt;
	return block;
}

void StagePartyActor(Player &actor, Point tile);

// The free tiles up to `radius` steps from `center`, nearest the companion first.
std::vector<Point> PartyTilesNear(const Player &actor, Point center, int radius)
{
	std::vector<Point> tiles;
	for (int r = 1; r <= radius; ++r)
		std::ranges::copy(PartyFreeTiles(actor, center, r), std::back_inserter(tiles));
	const Point from = actor.position.tile;
	std::ranges::stable_sort(tiles, {}, [from](Point tile) { return from.WalkingDistance(tile); });
	return tiles;
}

// Back to the hero: a walk to the nearest free tile within `radius` of the hero it can reach (a few path searches).
bool PartyRegroup(Player &actor, PartyIntent &intent, int radius)
{
	int searches = 6;
	for (const Point tile : PartyTilesNear(actor, PartyOwnerOf(actor).position.tile, radius)) {
		if (searches-- == 0)
			break;
		if (tile != actor.position.tile && PartyWalk(actor, tile, intent)) {
			intent.action = "regroup";
			return true;
		}
	}
	return false;
}

// Where a companion in danger steps back to (party_tactics::PickRetreat), with each tile's distances.
std::vector<std::pair<Point, party_tactics::RetreatOption>> PartyRetreatOptions(const Player &actor)
{
	std::vector<std::pair<Point, party_tactics::RetreatOption>> options;
	const Point from = actor.position.tile;
	const Point hero = PartyOwnerOf(actor).position.tile;
	for (int r = 1; r <= party_tactics::SafeDistance; ++r)
		for (const Point tile : PartyFreeTiles(actor, from, r))
			options.push_back({ tile, { PartyEnemyDistance(tile), hero.WalkingDistance(tile), r } });
	return options;
}

// The retreat tile it can reach, if any (a few path searches).
std::optional<Point> PartyRetreatTile(const Player &actor)
{
	auto options = PartyRetreatOptions(actor);
	std::vector<party_tactics::RetreatOption> distances;
	for (const auto &option : options)
		distances.push_back(option.second);
	const int now = PartyEnemyDistance(actor.position.tile);
	for (int searches = 6; searches > 0; --searches) {
		const int pick = party_tactics::PickRetreat(distances, now);
		if (pick < 0)
			return std::nullopt;
		if (PartyReachable(actor, options[pick].first))
			return options[pick].first;
		distances[pick].enemyDistance = -1;
	}
	return std::nullopt;
}

// A melee companion closes in on `target`: the first few steps of the way to it, then it looks again, as the target
// moves. FindPath takes the monster's own tile as the goal; the walk stops next to it.
bool PartyCloseIn(Player &actor, PartyIntent &intent, int target)
{
	MakePlrPath(actor, Monsters[target].position.future, false);
	if (actor.walkpath[0] == WALK_NONE)
		return false;
	constexpr int Steps = 3;
	for (int i = 0; i < Steps && actor.walkpath[i] != WALK_NONE; ++i)
		if (i == Steps - 1)
			actor.walkpath[Steps] = WALK_NONE;
	++intent.walks;
	intent.action = "close-in";
	return true;
}

// A companion far behind the hero that has not got closer for a while (a long way round, a tight corner) rejoins the
// hero, as hirelings do. Following and guarding only: an ordered position or target is kept.
bool PartyCatchUp(Player &actor, PartyIntent &intent)
{
	constexpr int FarBehind = 10;
	constexpr uint32_t StuckSeconds = 5;
	const uint32_t tick = GameLogicTicks;
	const uint32_t stuckTicks = StuckSeconds * PartyTps();
	const Player &owner = PartyOwnerOf(actor);
	const int distance = actor.position.tile.WalkingDistance(owner.position.tile);
	if (IsNoneOf(intent.order, PartyOrder::Follow, PartyOrder::Guard) || distance <= FarBehind) {
		intent.strandedAt.reset();
		return false;
	}
	if (!intent.strandedAt || distance < intent.strandedDistance - 1) {
		intent.strandedAt = tick;
		intent.strandedDistance = distance;
		return false;
	}
	if (tick - *intent.strandedAt < stuckTicks)
		return false;
	for (const Point tile : PartyTilesNear(owner, owner.position.tile, 2)) {
		if (!PosOkPlayer(actor, tile))
			continue;
		StagePartyActor(actor, tile);
		intent.strandedAt.reset();
		intent.action = "caught-up";
		return true;
	}
	return false;
}

party_tactics::Vitals PartyVitals(const Player &actor)
{
	party_tactics::Vitals vitals {
		.life = actor._pHitPoints,
		.maxLife = actor._pMaxHP,
		.mana = actor._pMana,
		.spellCost = actor._pClass == HeroClass::Sorcerer ? GetManaAmount(actor, SpellID::Firebolt) : 0,
		.ranged = !PartyMelee(actor),
	};
	for (const Item &item : actor.SpdList) {
		if (item.isEmpty())
			continue;
		vitals.healingPotion |= IsAnyOf(item._iMiscId, IMISC_HEAL, IMISC_FULLHEAL, IMISC_REJUV, IMISC_FULLREJUV);
		vitals.manaPotion |= IsAnyOf(item._iMiscId, IMISC_MANA, IMISC_FULLMANA, IMISC_REJUV, IMISC_FULLREJUV);
	}
	const Point from = actor.position.tile;
	for (size_t i = 0; i < ActiveMonsterCount; ++i) {
		const int id = ActiveMonsters[i];
		if (!PartyEnemy(id) || Monsters[id].isPlayerMinion())
			continue;
		const int distance = from.WalkingDistance(Monsters[id].position.tile);
		vitals.inReach += distance <= 1 ? 1 : 0;
		vitals.nearestEnemy = std::min(vitals.nearestEnemy, distance);
	}
	return vitals;
}

// Survival first, whatever the order or Awaken's step (party_tactics::ChooseReflex): drink when hurt, step back out of
// reach, stay out of the fight while badly hurt with nothing to drink. True when a reflex has the companion this frame;
// it then ends any Awaken step, and `party state` says which reflex decided. Drinking takes no time, so it never does.
bool DrivePartyReflex(Player &actor, PartyIntent &intent)
{
	using party_tactics::Reflex;
	const uint32_t tick = GameLogicTicks;
	const uint32_t tps = PartyTps();
	const party_tactics::Vitals vitals = PartyVitals(actor);
	Reflex reflex = party_tactics::ChooseReflex(vitals, intent.reflexes, tick, tps);
	if (IsAnyOf(reflex, Reflex::DrinkHealing, Reflex::DrinkMana)) {
		PartyDrink(actor, intent, reflex == Reflex::DrinkHealing);
		reflex = party_tactics::ChooseReflex(PartyVitals(actor), intent.reflexes, tick, tps);
	}
	// A held companion stands where it was told.
	if (intent.order == PartyOrder::Hold || IsNoneOf(reflex, Reflex::Retreat, Reflex::Recover)) {
		// A retreat already under way finishes before the order or Awaken takes over again.
		if (intent.reflex != Reflex::Retreat || (actor._pmode == PM_STAND && actor.walkpath[0] == WALK_NONE))
			intent.reflex = Reflex::None;
		return intent.reflex != Reflex::None;
	}
	const auto take = [&](Reflex taken) {
		intent.reflex = taken;
		if (!intent.step.done)
			EndPartyStep(intent.step, "reflex");
		return true;
	};
	if (intent.reflex == Reflex::Retreat && (actor.isWalking() || actor.walkpath[0] != WALK_NONE))
		return true; // on its way
	const bool idle = actor._pmode == PM_STAND && actor.walkpath[0] == WALK_NONE;
	if (reflex == Reflex::Retreat) {
		const bool shooting = IsAnyOf(actor._pmode, PM_RATTACK, PM_SPELL);
		// The shot it fights back with is loosed before it steps back again, unless it is badly hurt.
		if (shooting && party_tactics::LifePercent(vitals) >= party_tactics::RetreatLifePercent) {
			intent.reflex = Reflex::None;
			return false;
		}
		if (!shooting && actor._pmode != PM_STAND && !actor.isWalking())
			return take(Reflex::Retreat); // a swing or a hit to finish first
		if (const std::optional<Point> tile = PartyRetreatTile(actor)) {
			if (shooting)
				StartStand(actor, actor._pdir);
			if (PartyWalk(actor, *tile, intent)) {
				intent.reflexes.retreated = true;
				intent.action = "retreat";
				return take(Reflex::Retreat);
			}
		}
		// Cornered: it fights back. A recovering companion with no way out does the same.
		intent.reflex = Reflex::None;
		return false;
	}
	// Recover: by the hero, out of the fight. From there a ranged companion still shoots what is already in range.
	take(Reflex::Recover);
	if (IsAnyOf(actor._pmode, PM_RATTACK, PM_SPELL) && !PartyAttackValid(actor, intent.target))
		StartStand(actor, actor._pdir);
	if (!idle)
		return true;
	if (actor.position.tile.WalkingDistance(PartyOwnerOf(actor).position.tile) > 2 && PartyRegroup(actor, intent, 2))
		return true;
	const int target = PartyMelee(actor) ? -1 : PartyTarget(actor, intent, actor.position.tile, 10);
	if (target >= 0 && PartyAttackValid(actor, target) && PartyCanShoot(actor))
		PartyAttack(actor, intent, target);
	else
		intent.action = "recover";
	return true;
}

// Carries out Awaken's step for the current serial. A finished or impossible step hands the companion back to the rule.
void DriveAwakenStep(Player &actor, PartyIntent &intent)
{
	PartyStep &step = intent.step;
	if (step.kind == "engage") {
		const bool focused = intent.focus == step.monster;
		const auto lost = [&] { return PartyEnemy(step.monster) ? "no-shot" : "target-gone"; };
		if (actor._pmode == PM_RATTACK || actor._pmode == PM_SPELL) {
			if (PartyAttackValid(actor, step.monster, focused)) {
				actor.position.temp = Monsters[step.monster].position.future;
			} else {
				StartStand(actor, actor._pdir);
				EndPartyStep(step, lost());
			}
			return;
		}
		if (actor._pmode != PM_STAND || actor.walkpath[0] != WALK_NONE)
			return;
		if (!PartyAttackValid(actor, step.monster, focused))
			EndPartyStep(step, lost());
		else if (!PartyAttack(actor, intent, step.monster))
			EndPartyStep(step, "cannot-cast");
		return;
	}
	if (actor._pmode != PM_STAND || actor.walkpath[0] != WALK_NONE)
		return;
	if (step.kind == "walk") {
		if (actor.position.tile == step.tile)
			EndPartyStep(step, "arrived");
		else if (!PartyWalk(actor, step.tile, intent))
			EndPartyStep(step, "no-path");
		return;
	}
	intent.action = "standing";
}

// A melee companion's way of carrying out its order against `target`, which it cannot hit from where it stands.
bool DrivePartyMelee(Player &actor, PartyIntent &intent, int target)
{
	const Point hero = PartyOwnerOf(actor).position.tile;
	const Point enemy = Monsters[target].position.tile;
	switch (intent.order) {
	case PartyOrder::Guard: {
		// Body-block: stand next to the hero on the side the enemy comes from and let it come; one already at the hero is
		// fought.
		const Point block = hero + GetDirection(hero, enemy);
		if (actor.position.tile == block && enemy.WalkingDistance(hero) > 1) {
			intent.action = "blocking";
			return true;
		}
		if (const auto tile = PartyBlockTile(actor, target); tile && PartyWalk(actor, *tile, intent)) {
			intent.action = "block";
			return true;
		}
		return enemy.WalkingDistance(hero) <= 3 && PartyCloseIn(actor, intent, target);
	}
	case PartyOrder::Move:
	case PartyOrder::Aim:
		return false; // it holds its tile and fights what reaches it
	default:
		return PartyCloseIn(actor, intent, target);
	}
}

void DrivePartyActor(Player &actor, PartyIntent &intent)
{
	const Player &hero = PartyOwnerOf(actor);
	if (!actor.plractive || actor.hasNoLife() || !actor.isOnActiveLevel() || hero.hasNoLife())
		return;
	if (DrivePartyReflex(actor, intent))
		return;
	if (AwakenDrives(intent)) {
		DriveAwakenStep(actor, intent);
		return;
	}
	if (!intent.step.done)
		EndPartyStep(intent.step, "expired");
	if (intent.order == PartyOrder::Hold) {
		if (intent.action == "shot-released" && (actor._pmode == PM_RATTACK || actor._pmode == PM_SPELL))
			StartStand(actor, actor._pdir);
		return;
	}
	if (intent.focus >= 0 && (Monsters[intent.focus].isInvalid || Monsters[intent.focus].hasNoLife()
	                            || Monsters[intent.focus].rndItemSeed != intent.focusSeed)) {
		ClrPlrPath(actor);
		actor.destAction = ACTION_NONE;
		if (actor.isWalking() || actor._pmode == PM_RATTACK || actor._pmode == PM_SPELL)
			StartStand(actor, actor._pdir);
		// The attack order is done: back to following, which keeps fighting nearby enemies, rather than idling.
		intent.focus = intent.target = -1;
		intent.order = PartyOrder::Follow;
		++intent.serial;
		intent.action = "target-gone";
		EventPlrMsg(std::format("{}: target is down. Following you.", actor._pName));
		return;
	}
	const bool focused = intent.focus >= 0;
	if (actor._pmode == PM_RATTACK || actor._pmode == PM_SPELL) {
		// Track a moving target through the wind-up while its firing lane remains clear.
		if (PartyAttackValid(actor, intent.target, focused)) {
			actor.position.temp = Monsters[intent.target].position.future;
		} else {
			StartStand(actor, actor._pdir);
			intent.action = "lane-blocked";
		}
		return;
	}
	if (actor._pmode != PM_STAND || actor.walkpath[0] != WALK_NONE)
		return;
	if (PartyCatchUp(actor, intent))
		return;
	const Point from = actor.position.tile;
	const Point owner = hero.position.tile;
	const bool guard = intent.order == PartyOrder::Guard;
	const bool melee = PartyMelee(actor);
	// Move: go to the ordered tile, then hold it (the target search below still shoots from there).
	if (intent.order == PartyOrder::Move && intent.tile && from.WalkingDistance(*intent.tile) > 1
	    && (PartyWalkNear(actor, *intent.tile, 0, intent) || PartyWalkNear(actor, *intent.tile, 1, intent)))
		return;
	// Guard: back to the hero first, then defend from there.
	if (guard && from.WalkingDistance(owner) > 2 && PartyRegroup(actor, intent, 2))
		return;
	// A melee companion following stays closer to the hero than a ranged one goes.
	const int reach = guard ? 5 : melee ? 7 : 10;
	const int target = focused ? intent.focus : PartyTarget(actor, intent, guard ? owner : from, reach);
	if (target >= 0) {
		intent.target = target;
		if (PartyAttackValid(actor, target, focused)) {
			if (intent.order == PartyOrder::Aim) {
				intent.action = "aim-ready";
				return;
			}
			PartyAttack(actor, intent, target);
			return;
		}
		// Keep one native path in flight. Reconsider when it completes or an order interrupts it.
		if (melee) {
			if (DrivePartyMelee(actor, intent, target))
				return;
		} else if (guard) {
			if (const auto block = PartyBlockTile(actor, target); block && PartyWalk(actor, *block, intent)) {
				intent.action = "block";
				return;
			}
		} else if (intent.order != PartyOrder::Move) {
			for (const Point next : PartyFlankTiles(actor, target, focused, 48))
				if (PartyWalk(actor, next, intent))
					return;
		}
		// An ordered target beyond every nearby firing tile: close in instead of waiting.
		if (intent.order == PartyOrder::Focus && !melee) {
			if (const auto tile = PartyApproachTile(actor, target, focused); tile && PartyWalk(actor, *tile, intent))
				return;
		}
	}
	if (intent.order == PartyOrder::Follow && from.WalkingDistance(owner) > 4 && PartyRegroup(actor, intent, 2))
		return;
	intent.action = "waiting";
}
} // namespace

void ResetAwakenSoloParty()
{
	PartyIntents = {};
	LastPartyMark.reset();
	if (!gbIsMultiplayer && Players.size() == 3)
		for (int i = 1; i < 3; ++i)
			Players[i].plractive = false;
}

void ResetAwakenSoloPartyAddressee()
{
	PartyAddressee = 0;
	ClickAddressee = 1;
	LastListeningPulse.reset();
	NativeListening = false;
}

void PlaceHirelings();

void SpawnAwakenSoloParty()
{
	if (gbIsMultiplayer || Players.size() != 3)
		return;
	// The campaign brings the companions the hero hired, as they are. Survivors makes its pair afresh on every level.
	if (HirelingsEnabled()) {
		PlaceHirelings();
		return;
	}
	for (int i = 1; i < 3; ++i) {
		Player &actor = Players[i];
		const Point owner = MyPlayer->position.tile;
		for (int r = 1; r <= 4 && !actor.plractive; ++r)
			for (int x = -r; x <= r && !actor.plractive; ++x)
				for (int y = -r; y <= r && !actor.plractive; ++y) {
					const Point p = owner + Displacement { x, y };
					if (p == owner || (i == 2 && Players[1].plractive && p == Players[1].position.tile)
					    || !InDungeonBounds(p) || !PosOkPlayer(actor, p))
						continue;
					// Starting-item creation owns a temporary cursor atlas. Restore the live atlas afterward.
					FreeCursor();
					CreatePlayer(actor, i == 1 ? HeroClass::Rogue : HeroClass::Sorcerer);
					InitCursor();
					std::strcpy(actor._pName, i == 1 ? "Rogue" : "Sorcerer");
					actor.plractive = true;
					actor.friendlyMode = true;
					actor.plrlevel = currlevel;
					actor.plrIsOnSetLevel = setlevel;
					actor.position.tile = p;
					InitPlayerGFX(actor);
					InitPlayer(actor, true);
					StartStand(actor, Direction::South);
					if (leveltype == DTYPE_TOWN) {
						PartyIntents[i - 1].order = PartyOrder::Hold;
						PartyIntents[i - 1].action = "waiting-in-town";
					}
				}
	}
}

bool AwakenSoloPartyAvailable()
{
	if (gbIsMultiplayer || Players.size() != 3)
		return false;
	return !HirelingsEnabled() || IsHired(1) || IsHired(2);
}

bool IsAwakenSoloCompanion(const Player &actor)
{
	return AwakenSoloPartyAvailable() && actor.plractive && (&actor == &Players[1] || &actor == &Players[2]);
}

bool AwakenSoloListening()
{
	// The helper renews this while capture is active. A disconnect cannot leave the icon on.
	return AwakenSoloPartyAvailable() && (NativeListening || (LastListeningPulse.has_value()
	    && static_cast<uint32_t>(SDL_GetTicks() - *LastListeningPulse) < 950));
}

void SetAwakenSoloNativeListening(bool listening)
{
	NativeListening = listening;
}

namespace {
// Multiplayer: whether the hireling in `slot` is this player's own (async_hirelings.h).
bool OwnsNetHireling(int slot)
{
	for (const net::async::HostActor &entry : AsyncNetHostActors())
		if (entry.slot == slot && entry.owner == MyPlayerId)
			return true;
	return false;
}

// Multiplayer: this player's first hireling on the map, 0 when it has none.
int FirstNetHireling()
{
	for (const net::async::HostActor &entry : AsyncNetHostActors())
		if (entry.seated() && entry.owner == MyPlayerId && Players[entry.slot].plractive)
			return entry.slot;
	return 0;
}

// Points a companion at an order: what IssueAwakenSoloPartyOrder does to it in single player, and the host does to a
// multiplayer hireling when its owner orders it.
bool ApplyPartyOrder(Player &actor, PartyIntent &intent, PartyOrder order, int focus, std::optional<Point> tile)
{
	if ((focus >= 0 && !PartyEnemy(focus)) || (order == PartyOrder::Focus && focus < 0)
	    || (order == PartyOrder::Move && (!tile || !InDungeonBounds(*tile))))
		return false;
	if (!actor.plractive || actor.hasNoLife())
		return false;
	intent.order = order;
	if (focus >= 0) {
		intent.focus = focus;
		intent.focusSeed = Monsters[focus].rndItemSeed;
	} else if (IsAnyOf(order, PartyOrder::Follow, PartyOrder::Move, PartyOrder::Guard)) {
		intent.focus = -1;
	}
	intent.tile = order == PartyOrder::Move ? tile : std::nullopt;
	ClrPlrPath(actor);
	actor.destAction = ACTION_NONE;
	if (actor.isWalking() || actor._pmode == PM_RATTACK || actor._pmode == PM_SPELL)
		StartStand(actor, actor._pdir);
	intent.target = -1;
	++intent.serial;
	intent.step = {};
	intent.action = order == PartyOrder::Hold ? "holding" : "reassessing";
	return true;
}
} // namespace

bool OpenAwakenSoloPartyDialog(const Player *actor)
{
	const bool mine = actor != nullptr && (gbIsMultiplayer ? OwnsNetHireling(actor->getId()) : IsAwakenSoloCompanion(*actor));
	if (!mine || actor->hasNoLife() || !actor->isOnActiveLevel())
		return false;
	const int slot = actor->getId();
	PartyAddressee = slot;
	ClrPlrPath(*MyPlayer);
	MyPlayer->destAction = ACTION_NONE;
	StartStore(slot == 1 ? TalkID::AwakenRogue : TalkID::AwakenSorcerer);
	return true;
}

int AwakenSoloPartyDialogSlot()
{
	return PartyAddressee;
}

bool IssueAwakenSoloPartyOrder(int slot, PartyOrder order, int focus, std::optional<Point> tile, bool announce)
{
	if (!gbRunGame || PauseMode != 0)
		return false;
	if (gbIsMultiplayer) {
		// The player's own hirelings take orders through the host, which checks them and answers.
		if (!OwnsNetHireling(slot) || (order == PartyOrder::Focus && focus < 0) || AsyncNetRequestHirelingOrder(static_cast<uint8_t>(slot), static_cast<net::async::HirelingOrder>(order), focus, tile.value_or(Point {})) == 0)
			return false;
	} else {
		if (!AwakenSoloPartyAvailable() || slot < 1 || slot > 2)
			return false;
		auto &intent = PartyIntents[slot - 1];
		if (!ApplyPartyOrder(Players[slot], intent, order, focus, tile))
			return false;
		// The player gave an order: a spell the companion cannot cast is worth saying again.
		if (announce)
			intent.castNotice.Rearm();
	}
	Point marked = Players[slot].position.tile;
	if (focus >= 0)
		marked = Monsters[focus].position.tile;
	else if (tile)
		marked = *tile;
	else if (IsAnyOf(order, PartyOrder::Follow, PartyOrder::Guard))
		marked = MyPlayer->position.tile;
	LastPartyMark = PartyMark { marked, focus, order, PartyNow() };
	if (!announce)
		return true;
	const std::string_view name = PartyName(slot);
	switch (order) {
	case PartyOrder::Focus: EventPlrMsg(std::format("{}: attacking {}.", name, Monsters[focus].name())); break;
	case PartyOrder::Move: EventPlrMsg(std::format("{}: moving there and holding.", name)); break;
	case PartyOrder::Guard: EventPlrMsg(std::format("{}: guarding you.", name)); break;
	case PartyOrder::Follow: EventPlrMsg(std::format("{}: following you.", name)); break;
	default: EventPlrMsg(std::format("{}: {}", name, order == PartyOrder::Hold ? "holding" : "reassessing")); break;
	}
	return true;
}

namespace {
std::string NormalizePartyWords(std::string_view text)
{
	std::string result;
	for (const unsigned char ch : text) {
		if (ch >= 'A' && ch <= 'Z')
			result += static_cast<char>(ch - 'A' + 'a');
		else if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9'))
			result += static_cast<char>(ch);
		else if (!result.empty() && result.back() != ' ')
			result += ' ';
	}
	if (!result.empty() && result.back() == ' ')
		result.pop_back();
	return result;
}

bool IsBehindEnemy(Point owner, Point front, Point back)
{
	const int dx = back.x - owner.x;
	const int dy = back.y - owner.y;
	const int x = front.x - owner.x;
	const int y = front.y - owner.y;
	const int length2 = dx * dx + dy * dy;
	const int along = x * dx + y * dy;
	const int cross = x * dy - y * dx;
	return along > 0 && along < length2 && cross * cross <= 4 * length2;
}

int FindPartyFocus(std::string_view selector, std::optional<Point> voiceCursor)
{
	if (leveltype == DTYPE_TOWN || MyPlayer == nullptr)
		return -1;
	const Point owner = MyPlayer->position.tile;
	std::vector<int> visible;
	for (size_t i = 0; i < ActiveMonsterCount; ++i) {
		const int id = ActiveMonsters[i];
		const auto &m = Monsters[id];
		if (!m.hasNoLife() && !m.isInvalid && !CanTalkToMonst(m)
		    && owner.WalkingDistance(m.position.tile) <= 12
		    && IsTileLit(m.position.tile) && LineClearMissile(owner, m.position.tile))
			visible.push_back(id);
	}
	int chosen = -1;
	int best = 999;
	if (selector.starts_with("the "))
		selector.remove_prefix(4);
	const bool back = selector == "back line" || selector == "backline"
	    || selector == "enemy behind the front line" || selector == "enemy behind the frontline";
	std::optional<Point> location;
	if (selector == "here" || selector == "there" || selector == "this")
		location = voiceCursor.value_or(cursPosition);
	else if (selector.starts_with("at ")) {
		int x, y, end = 0;
		const std::string coordinates(selector.substr(3));
		if (std::sscanf(coordinates.c_str(), "%3d %3d%n", &x, &y, &end) != 2
		    || end != static_cast<int>(coordinates.size()) || !InDungeonBounds({ x, y }))
			return -1;
		location = Point { x, y };
	}
	if (location && !InDungeonBounds(*location))
		return -1;
	for (int id : visible) {
		const auto &m = Monsters[id];
		const Point position = m.position.tile;
		int score = owner.WalkingDistance(position);
		if (back) {
			const bool behind = std::any_of(visible.begin(), visible.end(), [&](int front) {
				return front != id && IsBehindEnemy(owner, Monsters[front].position.tile, position);
			});
			if (!behind)
				continue;
			score = -score;
		} else if (location) {
			const int distance = location->WalkingDistance(position);
			if (distance > 2)
				continue;
			score += distance * 100;
		} else {
			std::string_view name = m.name();
			const std::string normalizedName = NormalizePartyWords(name);
			name = normalizedName;
			if (name.starts_with("the "))
				name.remove_prefix(4);
			if (name != selector)
				continue;
		}
		if (score < best || (score == best && id < chosen)) {
			best = score;
			chosen = id;
		}
	}
	return chosen;
}

void StagePartyActor(Player &actor, Point tile)
{
	FixPlrWalkTags(actor);
	ClrPlrPath(actor);
	actor.destAction = ACTION_NONE;
	actor.position.tile = tile;
	StartStand(actor, actor._pdir);
}

bool StageAwakenSoloParty()
{
	if (currlevel != 1 || MyPlayer->hasNoLife())
		return false;
	auto &rogue = Players[1];
	const Point origin = MyPlayer->position.tile;
	const Point originalBow = rogue.position.tile;
	const Point originalCaster = Players[2].position.tile;
	for (size_t i = 0; i < ActiveMonsterCount; ++i) {
		const auto &m = Monsters[ActiveMonsters[i]];
		const Point enemy = m.position.tile;
		if (m.hasNoLife() || m.isInvalid || CanTalkToMonst(m) || origin.WalkingDistance(enemy) < 8)
			continue;
		for (int dx = -1; dx <= 1; ++dx) {
			for (int dy = -1; dy <= 1; ++dy) {
				if (std::abs(dx) + std::abs(dy) != 1) continue;
				const Point bow = enemy + Displacement { dx * 5, dy * 5 };
				const Point owner = enemy + Displacement { dx * 3, dy * 3 };
				const Point caster = enemy + Displacement { dx * 4 + dy, dy * 4 - dx };
				if (!InDungeonBounds(bow) || !InDungeonBounds(owner) || !InDungeonBounds(caster)
				    || !PosOkPlayer(rogue, bow) || !PosOkPlayer(rogue, owner) || !PosOkPlayer(rogue, caster)
				    || !LineClearMissile(bow, enemy))
					continue;
				for (const Point side : { bow + Displacement { 3 * dy, -3 * dx }, bow + Displacement { -3 * dy, 3 * dx } }) {
					if (!InDungeonBounds(side) || !PosOkPlayer(rogue, side) || !LineClearMissile(side, enemy))
						continue;
					StagePartyActor(*MyPlayer, owner);
					StagePartyActor(rogue, bow);
					StagePartyActor(Players[2], caster);
					PartyIntent preview;
					preview.order = PartyOrder::Aim;
					DrivePartyActor(rogue, preview);
					const bool usable = preview.target == static_cast<int>(ActiveMonsters[i]) && preview.walks == 1
					    && rogue.walkpath[1] != WALK_NONE;
					ClrPlrPath(rogue);
					if (usable) {
						PartyIntents = {};
						PartyIntents[0].order = PartyOrder::Hold;
						return true;
					}
					StagePartyActor(*MyPlayer, origin);
					StagePartyActor(rogue, originalBow);
					StagePartyActor(Players[2], originalCaster);
				}
			}
		}
	}
	return false;
}

// How far from the party Awaken sees monsters and may send a companion.
constexpr int PartyNearRadius = 20;

// Within PartyNearRadius tiles of the player or a companion, so every step a companion's menu offers qualifies.
bool PartyNear(Point tile)
{
	if (!InDungeonBounds(tile))
		return false;
	for (const Player &member : Players) {
		const Point at = member.position.tile;
		if (member.plractive && member.isOnActiveLevel() && std::max(std::abs(tile.x - at.x), std::abs(tile.y - at.y)) <= PartyNearRadius)
			return true;
	}
	return false;
}

// A live enemy near the party: the monsters `state` lists, and the only ones Awaken may target.
bool PartyNearEnemy(int id)
{
	if (!PartyEnemy(id) || Monsters[id].isPlayerMinion())
		return false;
	const Point tile = Monsters[id].position.tile;
	return tile.x >= 16 && tile.y >= 16 && PartyNear(tile); // unused monster slots sit outside the generated dungeon
}

std::string PartyJsonString(std::string_view text)
{
	std::string out = "\"";
	for (const char c : text) {
		if (c == '"' || c == '\\')
			out += '\\';
		if (static_cast<unsigned char>(c) >= 0x20)
			out += c;
	}
	return out + '"';
}

std::string_view PartyClassName(const Player &member)
{
	switch (member._pClass) {
	case HeroClass::Warrior: return "warrior";
	case HeroClass::Rogue: return "rogue";
	case HeroClass::Sorcerer: return "sorcerer";
	default: return "other";
	}
}

// The debug bridge's monster shape, for the live enemies near the party.
std::string PartyNearMonsters()
{
	const Point owner = MyPlayer->position.tile;
	std::string out = "[";
	for (size_t i = 0; i < ActiveMonsterCount; ++i) {
		const int id = ActiveMonsters[i];
		if (!PartyNearEnemy(id))
			continue;
		const Monster &m = Monsters[id];
		if (out.size() > 1)
			out += ',';
		out += std::format(R"({{"id":{},"name":{},"x":{},"y":{},"hp":{},"maxhp":{},"unique":{},"los":{}}})", id,
		    PartyJsonString(m.name()), m.position.tile.x, m.position.tile.y, m.hitPoints >> 6, m.maxHitPoints >> 6,
		    m.isUnique(), LineClearMissile(owner, m.position.tile));
	}
	return out + "]";
}

// How many path searches one companion's menu may run. Candidates past that are left out of the menu.
constexpr int PartyMenuPathSearches = 24;

// The ways the companion can carry out its current order right now, as bridge commands for Awaken to choose from. Only
// steps it can carry out are offered: walks to tiles it can path to, and shots it has the mana for. The menu is
// remembered, so a step taken from it is accepted even when the world moves on before the step arrives.
std::string PartyMenu(int slot)
{
	const Player &actor = Players[slot];
	PartyIntent &intent = PartyIntents[slot - 1];
	std::string menu = "[";
	std::vector<std::string> offered;
	const auto add = [&](std::string_view id, std::string command) {
		if (menu.size() > 1)
			menu += ',';
		menu += std::format(R"({{"id":"{}","cmd":"party {} {} {}"}})", id, slot, intent.serial, command);
		offered.push_back(std::move(command));
	};
	int searches = PartyMenuPathSearches;
	const auto reachable = [&](Point tile) {
		return tile != actor.position.tile && searches-- > 0 && PartyReachable(actor, tile);
	};
	// A walk to each of the first `count` of `tiles` the companion can reach.
	const auto walk = [&](std::string_view id, std::span<const Point> tiles, size_t count = 1) {
		for (const Point tile : party_steps::FirstReachable(tiles, count, reachable))
			add(id, std::format("walk {} {}", tile.x, tile.y));
	};
	if (actor.plractive && !actor.hasNoLife() && actor.isOnActiveLevel() && intent.order != PartyOrder::Hold) {
		const Point from = actor.position.tile;
		const Point owner = PartyOwnerOf(actor).position.tile;
		const bool focused = PartyEnemy(intent.focus);
		const bool guard = intent.order == PartyOrder::Guard;
		const bool melee = PartyMelee(actor);
		const bool hurt = actor._pHitPoints * 100 < actor._pMaxHP * party_tactics::RetreatLifePercent;
		if (intent.order == PartyOrder::Move && intent.tile && from.WalkingDistance(*intent.tile) > 1) {
			std::vector<Point> tiles = PartyFreeTiles(actor, *intent.tile, 0);
			std::ranges::copy(PartyFreeTiles(actor, *intent.tile, 1), std::back_inserter(tiles));
			walk("walk", tiles);
		}
		// Out of reach of the enemies, toward the hero: for a bow or a caster with an enemy close, or anyone hurt.
		if (PartyEnemyDistance(from) <= 3 && (!melee || hurt))
			if (const std::optional<Point> tile = PartyRetreatTile(actor))
				add("retreat", std::format("walk {} {}", tile->x, tile->y));
		const int target = focused ? intent.focus : PartyTarget(actor, intent, guard ? owner : from, guard ? 5 : melee ? 7 : 10);
		if (target >= 0) {
			if (PartyAttackValid(actor, target, focused) && PartyCanShoot(actor))
				add(melee ? "strike" : guard ? "intercept" : "shoot", std::format("engage {}", target));
			if (guard) {
				if (const std::optional<Point> block = PartyBlockTile(actor, target))
					walk("block", std::array { *block });
			} else if (intent.order != PartyOrder::Move && !melee) {
				walk("flank", PartyFlankTiles(actor, target, focused, 48), 2);
			}
			// To the enemy's side for a melee companion; within shooting range of an ordered target for the others.
			if (melee ? IsNoneOf(intent.order, PartyOrder::Move, PartyOrder::Aim) && (!guard || Monsters[target].position.tile.WalkingDistance(owner) <= 3)
			          : intent.order == PartyOrder::Focus)
				walk("approach", PartyApproachTiles(actor, target, focused));
		}
		if ((intent.order == PartyOrder::Follow && from.WalkingDistance(owner) > 4) || (hurt && intent.order != PartyOrder::Move && from.WalkingDistance(owner) > 2))
			walk("regroup", PartyTilesNear(actor, owner, 2));
		if (guard && from.WalkingDistance(owner) > 2)
			walk("close", PartyFreeTiles(actor, owner, 1));
	}
	add("stand", "stand");
	intent.offered.Offer(intent.serial, GameLogicTicks, std::move(offered));
	return menu + "]";
}

std::vector<std::string_view> PartyWords(std::string_view text)
{
	std::vector<std::string_view> words;
	for (size_t start = 0; start < text.size();) {
		const size_t end = std::min(text.find(' ', start), text.size());
		if (end > start)
			words.push_back(text.substr(start, end - start));
		start = end + 1;
	}
	return words;
}

bool PartyNumber(std::string_view word, int &value)
{
	const char *end = nullptr;
	const auto parsed = ParseInt<int>(word, 0, 1 << 20, &end);
	if (!parsed || end != word.data() + word.size())
		return false;
	value = *parsed;
	return true;
}

// Bridge `order SLOT attack ID | move X Y | guard | follow | hold`: the same order a Ctrl+click gives. A program sent it,
// so there is no chat line; the party panel shows the new order.
std::string PartyOrderCommand(const std::vector<std::string_view> &words)
{
	int slot = 0;
	int a = 0;
	int b = 0;
	if (words.size() < 3 || !PartyNumber(words[1], slot))
		return R"({"ok":false,"error":"usage: order SLOT attack ID|move X Y|guard|follow|hold"})";
	bool issued = false;
	if (words[2] == "attack" && words.size() == 4 && PartyNumber(words[3], a))
		issued = IssueAwakenSoloPartyOrder(slot, PartyOrder::Focus, a, std::nullopt, false);
	else if (words[2] == "move" && words.size() == 5 && PartyNumber(words[3], a) && PartyNumber(words[4], b))
		issued = IssueAwakenSoloPartyOrder(slot, PartyOrder::Move, -1, Point { a, b }, false);
	else if (words.size() == 3 && (words[2] == "guard" || words[2] == "follow" || words[2] == "hold"))
		issued = IssueAwakenSoloPartyOrder(slot, words[2] == "guard" ? PartyOrder::Guard : words[2] == "follow" ? PartyOrder::Follow : PartyOrder::Hold,
		    -1, std::nullopt, false);
	else
		return R"({"ok":false,"error":"unknown order"})";
	if (!issued)
		return R"({"ok":false,"error":"order refused"})";
	return std::format(R"({{"ok":true,"slot":{},"order":"{}","serial":{}}})", slot, PartyOrderName(PartyIntents[slot - 1].order), PartyIntents[slot - 1].serial);
}

// Bridge `SLOT SERIAL walk X Y | engage ID | stand`: Awaken's choice of how to carry out serial SERIAL. A choice for an
// older serial is refused, so a decision that raced a newer order never overrides it. A step the latest `state`
// offered is accepted as offered: its checks passed then, and if the world has moved on since, carrying it out ends at
// once with the reason in `step.ended`. Any other step must pass the same checks the menu makes: a tile the companion
// can path to, an enemy it has a clear shot at and the mana to shoot. On the companion bridge (`nearOnly`) its tile or
// enemy must also be near the party, as everything `state` shows is.
std::string AcceptAwakenStep(const std::vector<std::string_view> &words, bool nearOnly)
{
	int slot = 0;
	int serial = 0;
	int a = 0;
	int b = 0;
	if (words.size() < 3 || !PartyNumber(words[0], slot) || !PartyNumber(words[1], serial) || slot < 1 || slot > 2)
		return R"({"ok":false,"error":"usage: SLOT SERIAL walk X Y|engage ID|stand"})";
	Player &actor = Players[slot];
	PartyIntent &intent = PartyIntents[slot - 1];
	if (!actor.plractive || actor.hasNoLife() || !actor.isOnActiveLevel() || PauseMode != 0)
		return R"({"ok":false,"error":"companion unavailable"})";
	if (serial != intent.serial)
		return std::format(R"({{"ok":false,"error":"stale serial","serial":{}}})", intent.serial);
	// Life is at stake: the reflex finishes first, as `party state` says (decidedBy "reflex").
	if (intent.reflex != party_tactics::Reflex::None)
		return std::format(R"({{"ok":false,"error":"reflex","reflex":"{}"}})", party_tactics::ReflexName(intent.reflex));
	std::string said(words[2]);
	for (size_t i = 3; i < words.size(); ++i)
		said.append(" ").append(words[i]);
	const bool offered = intent.offered.Holds(serial, said, GameLogicTicks, party_steps::StepLifetimeTicks(PartyTps()));
	PartyStep step { .serial = serial, .done = false, .startTick = GameLogicTicks };
	if (words[2] == "walk" && words.size() == 5 && PartyNumber(words[3], a) && PartyNumber(words[4], b)
	    && intent.order != PartyOrder::Hold) {
		const Point tile { a, b };
		if (!offered) {
			if (nearOnly && !PartyNear(tile))
				return R"({"ok":false,"error":"tile is not near the party"})";
			if (!PosOkPlayer(actor, tile))
				return R"({"ok":false,"error":"illegal step"})";
			if (!PartyReachable(actor, tile))
				return R"({"ok":false,"error":"no path to that tile"})";
		}
		step.kind = "walk";
		step.tile = tile;
	} else if (words[2] == "engage" && words.size() == 4 && PartyNumber(words[3], a) && intent.order != PartyOrder::Hold) {
		if (!offered) {
			if (nearOnly && !PartyNearEnemy(a))
				return R"({"ok":false,"error":"no enemy with that id near the party"})";
			if (!PartyEnemy(a))
				return R"({"ok":false,"error":"illegal step"})";
			if (!PartyAttackValid(actor, a, intent.focus == a))
				return R"({"ok":false,"error":"no clear shot at that enemy"})";
			if (!PartyCanShoot(actor))
				return R"({"ok":false,"error":"not enough mana"})";
		}
		step.kind = "engage";
		step.monster = a;
	} else if (words[2] == "stand" && words.size() == 3) {
		step.kind = "stand";
	} else {
		return R"({"ok":false,"error":"illegal step"})";
	}
	ClrPlrPath(actor);
	actor.destAction = ACTION_NONE;
	if (step.kind == "stand" && actor._pmode != PM_STAND && !actor.isWalking())
		StartStand(actor, actor._pdir);
	intent.step = step;
	return std::format(R"({{"ok":true,"slot":{},"serial":{},"step":"{}"}})", slot, serial, step.kind);
}
} // namespace

static std::string DispatchAwakenSoloPartyCommand(std::string_view command, std::optional<Point> voiceCursor)
{
	if (!AwakenSoloPartyAvailable() || !gbRunGame)
		return R"({"ok":false,"error":"single-player party is inactive"})";
	if (command == "listening on") {
		LastListeningPulse = static_cast<uint32_t>(SDL_GetTicks());
		return R"({"ok":true})";
	}
	if (command == "listening off") {
		LastListeningPulse.reset();
		return R"({"ok":true})";
	}
	if (command == "smoke stage" && std::getenv("DX_AWAKEN_SOLO_SMOKE") != nullptr) {
		if (!StageAwakenSoloParty())
			return R"({"ok":false,"error":"could not stage a native encounter"})";
		return AwakenSoloPartyBridge("state");
	}
	if (std::getenv("DX_AWAKEN_SOLO_SMOKE") != nullptr) {
		if (command == "smoke dialog rogue" || command == "smoke dialog sorcerer") {
			const int slot = PartySlotNamed(command.substr(command.rfind(' ') + 1));
			if (slot == 0)
				return R"({"ok":false,"error":"no such companion"})";
			if (!OpenAwakenSoloPartyDialog(&Players[slot]))
				return R"({"ok":false,"error":"dialog unavailable"})";
			return AwakenSoloPartyBridge("state");
		}
		if (command == "smoke select" && (ActiveStore == TalkID::AwakenRogue || ActiveStore == TalkID::AwakenSorcerer)) {
			StoreEnter();
			return AwakenSoloPartyBridge("state");
		}
	}
	if (command == "state") {
		std::string result = std::format(R"({{"ok":true,"protocol":{}{},"policy":"authored-solo","dialog":"{}","listening":{},"addressee":{},"clickAddressee":{},"owner":{{"x":{},"y":{},"hp":{},"maxhp":{}}},"heroes":[)",
		    AwakenPartyProtocol, party_steps::PartyClockFields(PartyClockNow()), ActiveStore == TalkID::AwakenRogue ? PartyRole(1) : ActiveStore == TalkID::AwakenSorcerer ? PartyRole(2) : "",
		    AwakenSoloListening(), PartyAddressee, ClickAddressee, MyPlayer->position.tile.x, MyPlayer->position.tile.y, MyPlayer->_pHitPoints >> 6, MyPlayer->_pMaxHP >> 6);
		for (int i = 1; i < 3; ++i) {
			const auto &a = Players[i];
			const auto &c = PartyIntents[i - 1];
			if (i == 2) result += ',';
			const bool expired = !c.step.done && !AwakenDrives(c);
			result += std::format(R"({{"slot":{},"name":{},"class":"{}","active":{},"x":{},"y":{},"hp":{},"maxhp":{},"mana":{},"mode":{},"moving":{},"action":"{}","order":"{}","serial":{},"walks":{},"releases":{},"target":{},"focus":{},"tileX":{},"tileY":{},"decidedBy":"{}","reflex":"{}","potions":{},"manaPotions":{},"step":{},"menu":{}}})",
			    i, PartyJsonString(PartyName(i)), PartyClassName(a), a.plractive, a.position.tile.x, a.position.tile.y, a._pHitPoints, a._pMaxHP, a._pMana, static_cast<int>(a._pmode), a.isWalking(),
			    c.action, PartyOrderName(c.order), c.serial, c.walks, c.releases, c.target, c.focus, c.tile ? c.tile->x : -1, c.tile ? c.tile->y : -1,
			    c.reflex != party_tactics::Reflex::None ? "reflex" : AwakenDrives(c) ? "awaken" : "rules",
			    party_tactics::ReflexName(c.reflex != party_tactics::Reflex::None ? c.reflex : c.reflexes.ShowsDrink(GameLogicTicks, PartyTps()) ? c.drink : c.reflex), PartyBeltPotions(a, true), PartyBeltPotions(a, false),
			    party_steps::PartyStepJson(c.step.kind, c.step.serial, c.step.done || expired, expired ? "expired" : c.step.ended, c.step.startTick, expired ? std::optional<uint32_t>(GameLogicTicks) : c.step.endTick),
			    PartyMenu(i));
		}
		return result + R"(],"monsters":)" + PartyNearMonsters() + "}";
	}
	if (command.starts_with("order ") || (!command.empty() && command[0] >= '1' && command[0] <= '2')) {
		const auto words = PartyWords(command);
		return words[0] == "order" ? PartyOrderCommand(words) : AcceptAwakenStep(words, false);
	}
	if (command.starts_with("command "))
		command.remove_prefix(8);
	const std::string normalized = NormalizePartyWords(command);
	std::string_view phrase = normalized;
	int slot = PartyAddressee;
	for (auto [name, role] : { std::pair { std::string_view("warrior "), std::string_view("warrior") }, std::pair { std::string_view("rogue "), std::string_view("rogue") },
	         std::pair { std::string_view("sorcerer "), std::string_view("sorcerer") }, std::pair { std::string_view("sorc "), std::string_view("sorcerer") } }) {
		if (!phrase.starts_with(name))
			continue;
		slot = PartySlotNamed(role);
		if (slot == 0)
			return R"({"ok":false,"error":"no such companion"})";
		phrase.remove_prefix(name.size());
		break;
	}
	// Called once an order went through: later unnamed voice and chat orders go to the same companion.
	const auto replyFor = [&](std::string_view order) {
		PartyAddressee = slot;
		std::string state = AwakenSoloPartyBridge("state");
		state.pop_back();
		return state + std::format(R"(,"role":"{}","order":"{}"}})", PartyRole(slot), order);
	};
	const bool attackFocus = phrase.starts_with("attack ");
	if (attackFocus || phrase.starts_with("target ")) {
		const int focus = FindPartyFocus(phrase.substr(7), voiceCursor);
		if (focus < 0) {
			EventPlrMsg("No visible enemy matches that order.");
			return R"({"ok":false,"error":"no visible enemy matches"})";
		}
		if (slot == 0)
			slot = FirstPartySlot();
		if (!IssueAwakenSoloPartyOrder(slot, attackFocus ? PartyOrder::Focus : PartyOrder::Aim, focus))
			return R"({"ok":false,"error":"companion unavailable"})";
		if (!attackFocus)
			EventPlrMsg(std::format("{}: targeting {}.", Players[slot]._pName, Monsters[focus].name()));
		return replyFor(attackFocus ? "focus" : "target");
	}
	if (phrase == "move here" || phrase == "go here") {
		if (slot == 0)
			slot = FirstPartySlot();
		if (!IssueAwakenSoloPartyOrder(slot, PartyOrder::Move, -1, voiceCursor.value_or(cursPosition)))
			return R"({"ok":false,"error":"companion unavailable"})";
		return replyFor("move");
	}
	for (const auto &option : SoloPartyCommands) {
		if (phrase != option.phrase && phrase != option.wire)
			continue;
		if (slot == 0)
			return R"({"ok":false,"error":"name a companion first"})";
		if (!IssueAwakenSoloPartyOrder(slot, option.order))
			return R"({"ok":false,"error":"companion unavailable"})";
		return replyFor(option.wire);
	}
	return R"({"ok":false,"error":"unknown companion order"})";
}

std::string AwakenSoloPartyBridge(std::string_view command)
{
	return DispatchAwakenSoloPartyCommand(command, std::nullopt);
}

std::string AwakenSoloPartyCompanionRequest(std::string_view command)
{
	if (command == "state")
		return AwakenSoloPartyBridge(command);
	const auto words = PartyWords(command);
	const bool order = words.size() >= 3 && words[0] == "order";
	const bool step = words.size() >= 3 && (words[0] == "1" || words[0] == "2");
	if (!order && !step)
		return R"({"ok":false,"error":"not available on the companion bridge"})";
	if (!AwakenSoloPartyAvailable() || !gbRunGame || MyPlayer == nullptr)
		return R"({"ok":false,"error":"single-player party is inactive"})";
	// Awaken acts only on what `state` shows it: enemies and tiles near the player or a companion. A step checks that
	// itself, unless the menu it came from offered it.
	if (!order)
		return AcceptAwakenStep(words, true);
	int a = 0;
	int b = 0;
	const std::string_view verb = words[2];
	if (verb == "attack" && words.size() == 4 && PartyNumber(words[3], a) && !PartyNearEnemy(a))
		return R"({"ok":false,"error":"no enemy with that id near the party"})";
	if (verb == "move" && words.size() == 5 && PartyNumber(words[3], a) && PartyNumber(words[4], b) && !PartyNear({ a, b }))
		return R"({"ok":false,"error":"tile is not near the party"})";
	// The words checked above are the words carried out, so nothing but an order can run from here.
	return PartyOrderCommand(words);
}

#ifdef DAMNATION_DEBUG_BRIDGE
namespace {
// Measurement only: what each party member (0: the hero) did since the last reset.
struct PartyTally {
	int kills = 0;
	int64_t damage = 0;
	int drinks = 0;
};
std::array<PartyTally, MAX_PLRS> PartyTallies;

// Single player: the hero and its companions. Multiplayer: the hirelings this host simulates.
PartyTally *PartyTallyFor(const Player &member)
{
	const bool counted = gbIsMultiplayer ? AsyncNetIsHostActor(member) : Players.size() == 3 && (&member == MyPlayer || IsAwakenSoloCompanion(member));
	return counted ? &PartyTallies[member.getId()] : nullptr;
}

// A wound of a known size, so a test sees the reflexes act (no damage source to arrange). Returns the new life.
int SetPartyLifePercent(Player &member, int percent)
{
	const int life = member._pMaxHP * percent / 100;
	member._pHPBase += life - member._pHitPoints;
	member._pHitPoints = life;
	return life;
}

std::optional<HeroClass> PartyClassNamed(std::string_view name)
{
	if (name == "warrior") return HeroClass::Warrior;
	if (name == "rogue") return HeroClass::Rogue;
	if (name == "sorcerer") return HeroClass::Sorcerer;
	return std::nullopt;
}

// Levels a fresh level-1 character up to `level` as NextPlrLevel does, spending each level's five stat points the way
// the class needs them, and gives it the experience that level starts with.
void LevelPartyMember(Player &member, int level)
{
	while (member.getCharacterLevel() < level) {
		member.setCharacterLevel(member.getCharacterLevel() + 1);
		const int life = member.getClassAttributes().lvlLife;
		member._pMaxHP += life;
		member._pMaxHPBase += life;
		const int mana = member.getClassAttributes().lvlMana;
		member._pMaxMana += mana;
		member._pMaxManaBase += mana;
		switch (member._pClass) {
		case HeroClass::Warrior: ModifyPlrStr(member, 3); ModifyPlrVit(member, 2); break;
		case HeroClass::Rogue: ModifyPlrDex(member, 3); ModifyPlrStr(member, 1); ModifyPlrVit(member, 1); break;
		default: ModifyPlrMag(member, 3); ModifyPlrVit(member, 1); ModifyPlrDex(member, 1); break;
		}
	}
	member._pStatPts = 0;
	member._pExperience = level > 1 ? GetNextExperienceThresholdForLevel(level - 1) : 0;
	if (member._pClass == HeroClass::Sorcerer)
		member._pSplLvl[static_cast<int8_t>(SpellID::Firebolt)] = static_cast<uint8_t>(std::max(2, 1 + level / 3));
}

// The droppable base item of one of `types` that a level-`level` monster can drop, the member meets the requirements
// of and that hits or protects best.
std::optional<_item_indexes> PartyGearBase(const Player &member, int level, std::initializer_list<ItemType> types, bool oneHanded)
{
	std::optional<_item_indexes> best;
	int bestScore = -1;
	for (size_t i = 0; i < AllItemsList.size(); ++i) {
		const ItemData &data = AllItemsList[i];
		if (data.dropRate == 0 || data.iMinMLvl > level || std::find(types.begin(), types.end(), data.itype) == types.end()
		    || (oneHanded && data.iLoc != ILOC_ONEHAND) || data.iMinStr > member._pBaseStr || data.iMinMag > member._pBaseMag
		    || data.iMinDex > member._pBaseDex)
			continue;
		const int score = data.iMinDam + data.iMaxDam + data.iMinAC + data.iMaxAC;
		if (score > bestScore) {
			bestScore = score;
			best = static_cast<_item_indexes>(i);
		}
	}
	return best;
}

// Plain (non-magic) gear for a level-`level` member of its class, and potions on its belt: healing for everyone, mana
// for a Sorcerer. Seeds are fixed, so the same command gives the same items every time.
void EquipPartyMember(Player &member, int level)
{
	uint32_t seed = 0xDB000000U + static_cast<uint32_t>(member.getId()) * 0x100U;
	const auto make = [&](_item_indexes index) {
		Item item;
		InitializeItem(item, index);
		item._iSeed = seed++;
		item._iIdentified = true;
		item.updateRequiredStatsCacheForPlayer(member);
		return item;
	};
	const auto wear = [&](inv_body_loc slot, std::optional<_item_indexes> index) {
		member.InvBody[slot].clear();
		if (index)
			member.InvBody[slot] = make(*index);
	};
	const bool warrior = member._pClass == HeroClass::Warrior;
	const bool rogue = member._pClass == HeroClass::Rogue;
	wear(INVLOC_HAND_LEFT, warrior ? PartyGearBase(member, level, { ItemType::Sword, ItemType::Mace, ItemType::Axe }, true)
	        : rogue                ? PartyGearBase(member, level, { ItemType::Bow }, false)
	                               : PartyGearBase(member, level, { ItemType::Staff }, false));
	wear(INVLOC_HAND_RIGHT, warrior ? PartyGearBase(member, level, { ItemType::Shield }, true) : std::nullopt);
	wear(INVLOC_CHEST, PartyGearBase(member, level, { ItemType::LightArmor, ItemType::MediumArmor, ItemType::HeavyArmor }, false));
	wear(INVLOC_HEAD, PartyGearBase(member, level, { ItemType::Helm }, false));
	for (Item &item : member.SpdList)
		item.clear();
	const int healing = &member == MyPlayer ? 8 : 4;
	for (int i = 0; i < healing; ++i)
		AutoPlaceItemInBelt(member, make(IDI_HEAL), true);
	if (member._pClass == HeroClass::Sorcerer && &member != MyPlayer)
		for (int i = 0; i < 4; ++i)
			AutoPlaceItemInBelt(member, make(IDI_MANA), true);
	CalcPlrInv(member, true);
	member._pHitPoints = member._pMaxHP;
	member._pHPBase = member._pMaxHPBase;
	member._pMana = member._pMaxMana;
	member._pManaBase = member._pMaxManaBase;
}
} // namespace

void TallyAwakenSoloPartyHit(const Player &member, int damage, bool killed)
{
	if (PartyTally *tally = PartyTallyFor(member)) {
		tally->damage += std::max(0, damage);
		tally->kills += killed ? 1 : 0;
	}
}

void TallyAwakenSoloPartyDrink(const Player &member)
{
	if (PartyTally *tally = PartyTallyFor(member))
		++tally->drinks;
}

std::string AwakenSoloPartyDebug(std::string_view command)
{
	if (gbIsMultiplayer || Players.size() != 3 || !gbRunGame || MyPlayer == nullptr)
		return R"({"ok":false,"error":"single-player party is inactive"})";
	const auto words = PartyWords(command);
	int slot = 0;
	int level = 0;
	if (words.size() == 4 && words[0] == "debug-companion" && PartyNumber(words[1], slot) && PartyNumber(words[3], level)) {
		const std::optional<HeroClass> heroClass = PartyClassNamed(words[2]);
		if (slot < 1 || slot > 2 || !heroClass || level < 1 || level > 50)
			return R"({"ok":false,"error":"usage: debug-companion 1|2 warrior|rogue|sorcerer LEVEL"})";
		Player &actor = Players[slot];
		if (!actor.plractive || !actor.isOnActiveLevel())
			return R"({"ok":false,"error":"companion is not on this level"})";
		const Point tile = actor.position.tile;
		FixPlrWalkTags(actor);
		ClrPlrPath(actor);
		FreeCursor();
		CreatePlayer(actor, *heroClass);
		InitCursor();
		std::string name(words[2]);
		name[0] = static_cast<char>(name[0] - 'a' + 'A');
		CopyUtf8(actor._pName, name, PlayerNameLength);
		actor.plractive = true;
		actor.friendlyMode = true;
		actor.plrlevel = currlevel;
		actor.plrIsOnSetLevel = setlevel;
		actor.position.tile = tile;
		LevelPartyMember(actor, level);
		EquipPartyMember(actor, level);
		InitPlayerGFX(actor);
		InitPlayer(actor, true);
		StartStand(actor, Direction::South);
		PartyIntents[slot - 1] = {};
		if (leveltype == DTYPE_TOWN)
			PartyIntents[slot - 1].order = PartyOrder::Hold;
		PartyTallies[slot] = {};
		return std::format(R"({{"ok":true,"slot":{},"class":"{}","level":{},"hp":{},"maxhp":{},"mana":{}}})", slot, words[2], level,
		    actor._pHitPoints >> 6, actor._pMaxHP >> 6, actor._pMana >> 6);
	}
	if (words.size() == 2 && words[0] == "debug-hero" && PartyNumber(words[1], level)) {
		if (level < 1 || level > 50 || MyPlayer->getCharacterLevel() != 1)
			return R"({"ok":false,"error":"usage: debug-hero LEVEL, once, on a level-1 hero"})";
		LevelPartyMember(*MyPlayer, level);
		EquipPartyMember(*MyPlayer, level);
		return std::format(R"({{"ok":true,"level":{},"hp":{},"maxhp":{}}})", level, MyPlayer->_pHitPoints >> 6, MyPlayer->_pMaxHP >> 6);
	}
	int seed = 0;
	if ((words.size() == 2 || words.size() == 3) && words[0] == "debug-warp" && PartyNumber(words[1], level)
	    && (words.size() == 2 || PartyNumber(words[2], seed))) {
		if (level < 1 || level > 16 || MyPlayer->hasNoLife() || MyPlayer->_pLvlChanging)
			return R"({"ok":false,"error":"usage: debug-warp DUNGEON_LEVEL [SEED]"})";
		// The same seed gives the same levels, as DAMNATIONX_HOST_LEVEL_SEED does for the host.
		if (words.size() == 3) {
			for (int i = 1; i < NUMLEVELS; ++i) {
				DungeonSeeds[i] = static_cast<uint32_t>(seed) * 2654435761U + static_cast<uint32_t>(i) * 40503U;
				LevelSeeds[i] = std::nullopt;
			}
		}
		StartNewLvl(*MyPlayer, WM_DIABNEXTLVL, level);
		return std::format(R"({{"ok":true,"level":{}}})", level);
	}
	if (words.size() == 1 && words[0] == "debug-open-doors") {
		// A scripted player that only clicks monsters then reaches every room; the same for every measured run.
		int opened = 0;
		for (int i = 0; i < ActiveObjectCount; ++i) {
			Object &door = Objects[ActiveObjects[i]];
			if (door.isDoor() && door._oVar4 == 0) { // closed
				SyncOpObject(Players[1], CMD_OPENDOOR, door); // as a door another player opened: no message
				++opened;
			}
		}
		return std::format(R"({{"ok":true,"opened":{}}})", opened);
	}
	int percent = 0;
	if (words.size() == 3 && words[0] == "debug-life" && PartyNumber(words[1], slot) && PartyNumber(words[2], percent)) {
		if (slot > 2 || percent < 1 || percent > 100 || !Players[slot].plractive || Players[slot].hasNoLife())
			return R"({"ok":false,"error":"usage: debug-life 0|1|2 PERCENT, on a living party member"})";
		const int life = SetPartyLifePercent(Players[slot], percent);
		return std::format(R"({{"ok":true,"slot":{},"hp":{},"maxhp":{}}})", slot, life, Players[slot]._pMaxHP);
	}
	if (words.size() == 1 && words[0] == "debug-tally") {
		std::string out = R"({"ok":true,"members":[)";
		for (int i = 0; i < 3; ++i)
			out += std::format(R"({}{{"slot":{},"kills":{},"damage":{},"drinks":{}}})", i == 0 ? "" : ",", i, PartyTallies[i].kills,
			    PartyTallies[i].damage >> 6, PartyTallies[i].drinks);
		return out + "]}";
	}
	if (words.size() == 2 && words[0] == "debug-tally" && words[1] == "reset") {
		PartyTallies = {};
		return R"({"ok":true})";
	}
	return R"({"ok":false,"error":"debug commands: debug-companion SLOT CLASS LEVEL, debug-hero LEVEL, debug-warp LEVEL [SEED], debug-open-doors, debug-life SLOT PERCENT, debug-tally [reset]"})";
}
#endif

void ReleaseAwakenSoloPartySteps()
{
	for (PartyIntent &intent : PartyIntents)
		if (!intent.step.done)
			EndPartyStep(intent.step, "released");
}

std::string AwakenSoloPartyVoiceCommand(std::string_view transcript, int cursorX, int cursorY)
{
	return DispatchAwakenSoloPartyCommand(std::string("command ") + std::string(transcript), Point { cursorX, cursorY });
}

void SendAwakenSoloPartyChat(std::string_view text)
{
	const auto reply = AwakenSoloPartyBridge(std::string("command ") + std::string(text));
	if (!reply.starts_with(R"({"ok":true)"))
		EventPlrMsg("Try: Rogue, follow me. Orders: hold, guard me, get a clear shot, take the shot.");
}

bool AwakenSoloPartyClick(bool rightButton)
{
	// In multiplayer, the player's own hirelings take Ctrl+click orders (async_hirelings.h).
	const bool net = gbIsMultiplayer;
	if (!gbRunGame || MyPlayer == nullptr || MyPlayer->hasNoLife() || (net ? FirstNetHireling() == 0 : !AwakenSoloPartyAvailable()))
		return false;
	const int slot = net ? (OwnsNetHireling(ClickAddressee) && Players[ClickAddressee].plractive ? ClickAddressee : FirstNetHireling())
	                     : (Players[ClickAddressee].plractive ? ClickAddressee : FirstPartySlot());
	if (!rightButton && PlayerUnderCursor != nullptr && !PlayerUnderCursor->hasNoLife()
	    && (net ? OwnsNetHireling(PlayerUnderCursor->getId()) : IsAwakenSoloCompanion(*PlayerUnderCursor))) {
		ClickAddressee = static_cast<int>(PlayerUnderCursor->getId());
		if (!net)
			LastPartyMark = PartyMark { PlayerUnderCursor->position.tile, -1, PartyIntents[ClickAddressee - 1].order, PartyNow() };
		EventPlrMsg(std::format("Orders go to the {}.", PlayerUnderCursor->_pName));
		return true;
	}
	const Point tile = host::WalkTarget(cursPosition);
	bool issued;
	if (rightButton)
		issued = IssueAwakenSoloPartyOrder(slot, PartyOrder::Follow);
	else if (pcursmonst != -1 && PartyEnemy(pcursmonst))
		issued = IssueAwakenSoloPartyOrder(slot, PartyOrder::Focus, pcursmonst);
	else if (PlayerUnderCursor == MyPlayer || tile.WalkingDistance(MyPlayer->position.tile) <= 1)
		issued = IssueAwakenSoloPartyOrder(slot, PartyOrder::Guard);
	else
		issued = IssueAwakenSoloPartyOrder(slot, PartyOrder::Move, -1, tile);
	if (!issued)
		EventPlrMsg(std::format("{} cannot take that order now.", PartyName(slot)));
	return true;
}

namespace {
std::optional<Point> PartyMarkOnScreen(Point tile)
{
	Point projected;
	if (!fpv::SkipIsometricWorld())
		projected = GetScreenPosition(tile) + Displacement { 32, -16 };
	else if (!host::DrawsWorld3D() || !host::ProjectWorldTile(tile, 0.05F, projected))
		return std::nullopt;
	return ScreenToUi(projected);
}

// An isometric diamond outline, twice as wide as it is tall, around a tile's centre.
void DrawPartyDiamond(const Surface &out, Point tile, int radius, uint8_t color)
{
	const auto centre = PartyMarkOnScreen(tile);
	if (!centre)
		return;
	for (int row = -radius; row <= radius; ++row) {
		const int half = 2 * (radius - std::abs(row));
		DrawHorizontalLine(out, { centre->x - half - 1, centre->y + row }, 3, color);
		DrawHorizontalLine(out, { centre->x + half - 1, centre->y + row }, 3, color);
	}
}

uint8_t PartyOrderColor(PartyOrder order)
{
	switch (order) {
	case PartyOrder::Focus: return PAL8_RED;
	case PartyOrder::Move: return PAL8_YELLOW;
	case PartyOrder::Guard: return PAL8_BLUE;
	default: return PAL16_BEIGE;
	}
}

std::string PartyOrderLabel(const PartyIntent &intent)
{
	switch (intent.order) {
	case PartyOrder::Focus: return PartyEnemy(intent.focus) ? std::format("Attack {}", Monsters[intent.focus].name()) : "Attack";
	case PartyOrder::Move: return intent.action == "walk" ? "Move there" : "Hold there";
	case PartyOrder::Guard: return intent.action == "block" ? "Guard you (blocking)" : "Guard you";
	case PartyOrder::Follow: return "Follow";
	case PartyOrder::Hold: return "Hold";
	case PartyOrder::Aim: return "Get a clear shot";
	case PartyOrder::Fire: return "Take the shot";
	}
	return "";
}
} // namespace

void DrawAwakenSoloParty(const Surface &out)
{
	if (!AwakenSoloPartyAvailable() || !gbRunGame || MyPlayer == nullptr)
		return;
	// Standing marks: each companion's live attack target and unreached hold tile.
	for (int i = 1; i < 3; ++i) {
		const PartyIntent &intent = PartyIntents[i - 1];
		if (!Players[i].plractive || Players[i].hasNoLife())
			continue;
		if (intent.order == PartyOrder::Focus && PartyEnemy(intent.focus))
			DrawPartyDiamond(out, Monsters[intent.focus].position.tile, 5, PAL8_RED);
		else if (intent.order == PartyOrder::Move && intent.tile && Players[i].position.tile.WalkingDistance(*intent.tile) > 1)
			DrawPartyDiamond(out, *intent.tile, 5, PAL8_YELLOW);
	}
	// The acknowledgement: a ring that closes in on the order's target for a second and a half.
	if (LastPartyMark) {
		const uint32_t age = PartyNow() - LastPartyMark->at;
		if (age < 1500) {
			const Point tile = PartyEnemy(LastPartyMark->monster) ? Point(Monsters[LastPartyMark->monster].position.tile) : LastPartyMark->tile;
			DrawPartyDiamond(out, tile, 18 - static_cast<int>(age) / 125, PartyOrderColor(LastPartyMark->order));
			RedrawViewport();
		} else {
			LastPartyMark.reset();
		}
	}
	// Who does what, which AI the player picked, and whether Awaken or the built-in rules decide each step.
	const bool leftPanelOpen = CharFlag || QuestLogIsOpen || IsStashOpen || IsVisualStoreOpen;
	const int x = leftPanelOpen ? GetLeftPanel().position.x + GetLeftPanel().size.width + 8 : 8;
	int y = IsSurvivorsMode() && !host::HideHud ? 104 : 8;
	const bool ctrl = (SDL_GetModState() & SDL_KMOD_CTRL) != 0;
	const bool awakenChosen = awaken_bridge::Chosen();
	std::vector<std::string> lines;
	for (int i = 1; i < 3; ++i) {
		const PartyIntent &intent = PartyIntents[i - 1];
		if (HirelingsEnabled() && !IsHired(i))
			continue;
		const std::string_view name = PartyName(i);
		if (!Players[i].plractive)
			lines.push_back(std::format("{}: away", name));
		else if (Players[i].hasNoLife())
			lines.push_back(std::format("{}: down", name));
		else if (intent.reflex != party_tactics::Reflex::None)
			lines.push_back(std::format("{}: {}", name, intent.reflex == party_tactics::Reflex::Retreat ? "stepping back" : "hurt, staying back"));
		else if (awakenChosen || AwakenDrives(intent))
			lines.push_back(std::format("{}: {}  [{}]", name, PartyOrderLabel(intent), AwakenDrives(intent) ? "Awaken" : "built-in"));
		else
			lines.push_back(std::format("{}: {}", name, PartyOrderLabel(intent)));
	}
	lines.emplace_back(!awakenChosen           ? "AI: built-in"
	        : awaken_bridge::Connected() ? "AI: Awaken"
	                                     : "AI: Awaken (not connected, using built-in)");
	if (ctrl) {
		lines.emplace_back("Click: attack / move here");
		lines.emplace_back("On yourself: guard   Right: follow");
	} else {
		lines.emplace_back("Hold Ctrl to give orders");
	}
	int width = 0;
	for (const std::string &line : lines)
		width = std::max(width, GetLineWidth(line) + 12);
	DrawHalfTransparentRectTo(out, x, y, width, static_cast<int>(lines.size()) * 16 + 2);
	for (size_t i = 0; i < lines.size(); ++i) {
		const bool addressee = ClickAddressee == static_cast<int>(i) + 1;
		DrawString(out, lines[i], Rectangle { { x + 6, y + 3 }, { width - 12, 16 } },
		    { .flags = i >= 2 ? UiFlags::ColorBlue : addressee ? UiFlags::ColorGold : UiFlags::ColorWhite });
		y += 16;
	}
}
