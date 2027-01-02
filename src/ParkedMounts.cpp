// mod-parked-mounts: a mount is called to the rider's side and left standing where the rider got off, like a horse
// tied at a post; a click on it puts the rider back in the saddle. Riders may name their mounts (.mount name).
//
// How: a mount spell's cast is stopped before its cast bar and a creature with the mount's look comes running to the
// rider (the call). Taking the mount aura off leaves that creature where the rider stood (the park). A right-click
// (spell click, or a talk) casts the same mount spell at once and the creature goes. Names go to AFK Roleplay's add-on.

#include "Chat.h"
#include "CommandScript.h"
#include "Config.h"
#include "Creature.h"
#include "CreatureScript.h"
#include "DatabaseEnv.h"
#include "GameTime.h"
#include "Log.h"
#include "Map.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "MotionMaster.h"
#include "MoveSpline.h"
#include "PathGenerator.h"
#include "Opcodes.h"
#include "Player.h"
#include "ScriptMgr.h"
#include "CellImpl.h"
#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "ScriptedGossip.h"
#include "SpellAuraEffects.h"
#include "SpellAuras.h"
#include "Spell.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "TemporarySummon.h"
#include "UpdateData.h"
#include "UpdateMask.h"
#include "WorldPacket.h"
#include "WorldSession.h"

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace Acore::ChatCommands;

namespace
{
    struct Cfg { bool on = true; uint32 minutes = 30; float range = 250.0f, air = 4.0f, from = 30.0f; bool whistle = true; uint32 whistleSound = 3980, whistleEmote = 463, whistleVisual = 0; } g;
    uint32 const MOUNT_ENTRY = 9905100;

    struct Parked { ObjectGuid mount; uint32 map = 0, spell = 0; bool coming = false; };
    struct Pending { uint32 hero = 0, spell = 0; bool call = false; Position at; };

    std::unordered_map<uint32, Parked> g_parked;                 // by character
    std::unordered_map<uint32, uint32> g_riding, g_display;     // the mount spell each rides, and its look
    // CoA's mounts often come in two spells: the one in the book is a shell that swaps itself for a flying or a ground
    // version in the same cast. While a rider gets on (g_byClick) neither the shell nor its version is a new call.
    std::unordered_set<uint32> g_byClick, g_quiet;               // getting on a parked mount; taken off by us
    std::vector<Pending> g_pending;
    std::unordered_map<uint32, std::unordered_map<uint32, std::string>> g_names;   // character -> spell -> name
    uint32 g_tick = 0;

    bool IsMount(SpellInfo const* s) { return s && s->HasAura(SPELL_AURA_MOUNTED); }

    // where mounts stay: the open world, out of combat, a real player
    bool Eligible(Player* p)
    {
        if (!g.on || !p || !p->GetSession() || p->GetSession()->IsBot() || !p->IsAlive() || p->IsInCombat() || p->IsInFlight() ||
            p->GetVehicle() || p->IsBeingTeleported())
            return false;
        Map* m = p->GetMap();
        return m && !m->Instanceable() && !m->IsBattlegroundOrArena();
    }

    // the look a mount spell gives, as the core picks it, for a mount we only know by its spell
    uint32 DisplayOf(uint32 spell)
    {
        SpellInfo const* s = sSpellMgr->GetSpellInfo(spell);
        if (!s)
            return 0;
        for (uint8 i = 0; i < MAX_SPELL_EFFECTS; ++i)
            if (s->Effects[i].ApplyAuraName == SPELL_AURA_MOUNTED)
                if (CreatureTemplate const* t = sObjectMgr->GetCreatureTemplate(s->Effects[i].MiscValue))
                    if (CreatureModel const* model = ObjectMgr::ChooseDisplayId(t))
                        return model->CreatureDisplayID;
        return 0;
    }

    std::string NameOf(Player* p, uint32 spell)
    {
        auto it = g_names.find(p->GetGUID().GetCounter());
        if (it != g_names.end())
            if (auto n = it->second.find(spell); n != it->second.end())
                return n->second;
        return "Mount";
    }

    void SendHome(uint32 hero)
    {
        auto it = g_parked.find(hero);
        if (it == g_parked.end())
            return;
        if (Player* p = ObjectAccessor::FindPlayerByLowGUID(hero))
            if (Creature* c = ObjectAccessor::GetCreature(*p, it->second.mount))
                c->DespawnOrUnsummon();
        g_parked.erase(it);
    }

    // whose mount a creature is (0: none of ours)
    uint32 OwnerOf(ObjectGuid const& mount)
    {
        for (auto const& [hero, pk] : g_parked)
            if (pk.mount == mount)
                return hero;
        return 0;
    }

    // the name over a mount: AFK Roleplay's add-on (mod-ollama-chat-coa) puts a name and a title on any creature the realm
    // names, through CoA64's AFKSetUnitName; it asks for each creature it meets ("AFKRP nm <guid>"), and we answer for
    // mounts. A pet number would show the name without it, but the client then treats the mount as a pet: no clicking.
    void TellName(Player* to, Creature* c)
    {
        uint32 const hero = OwnerOf(c->GetGUID());
        if (!to || !hero)
            return;
        Player* owner = ObjectAccessor::FindPlayerByLowGUID(hero);
        char hex[24];
        std::snprintf(hex, sizeof(hex), "0x%016llX", (unsigned long long)c->GetGUID().GetRawValue());
        std::string body = std::string("AFKRP\tnm\t") + hex + "\t" + c->GetName() + "\t" +
                           (owner ? std::string(owner->GetName()) + "'s Mount" : std::string("Mount"));
        WorldPacket data;
        ChatHandler::BuildChatPacket(data, CHAT_MSG_WHISPER, LANG_ADDON, to, to, body);
        to->SendDirectMessage(&data);
    }

    // the ParkedMounts add-on asks whose mount its target is ("PMOUNT who <guid>"): the owner gets the guid and the name
    // back and shows its buttons (name it, send it home); nobody else gets an answer
    void TellOwner(Player* p, ObjectGuid const& mount)
    {
        auto it = g_parked.find(p->GetGUID().GetCounter());
        if (it == g_parked.end() || it->second.mount != mount)
            return;
        std::string name;
        if (auto n = g_names.find(it->first); n != g_names.end())
            if (auto own = n->second.find(it->second.spell); own != n->second.end())
                name = own->second;
        char hex[24];
        std::snprintf(hex, sizeof(hex), "0x%016llX", (unsigned long long)mount.GetRawValue());
        WorldPacket data;
        ChatHandler::BuildChatPacket(data, CHAT_MSG_WHISPER, LANG_ADDON, p, p, std::string("PMOUNT\town\t") + hex + "\t" + name);
        p->SendDirectMessage(&data);
    }

    void Rename(Creature* c, std::string const& name)
    {
        c->SetName(name);
        std::list<Player*> close;
        Acore::AnyPlayerInObjectRangeCheck check(c, 100.0f);
        Acore::PlayerListSearcher<Acore::AnyPlayerInObjectRangeCheck> searcher(c, close, check);
        Cell::VisitObjects(c, searcher, 100.0f);
        for (Player* p : close)
            TellName(p, c);
    }

    // put the mount down: on the ground at `at`, facing `face` (or as the rider faced)
    // a spot some way off from which the mount can run to `to`: behind or beside the rider, on a path that really
    // leads there (not across a chasm); none found: it appears at `to`
    bool StartFrom(Player* p, Position const& to, Position& from)
    {
        for (int i = 0; i < 8; ++i)
        {
            float a = p->GetOrientation() + float(M_PI) + (i % 2 ? 1.0f : -1.0f) * float(i / 2) * 0.6f;
            Position at = p->GetNearPosition(g.from, a - p->GetOrientation());
            float h = p->GetMap()->GetHeight(p->GetPhaseMask(), at.GetPositionX(), at.GetPositionY(), at.GetPositionZ() + 5.0f, true, 30.0f);
            if (h <= INVALID_HEIGHT || std::abs(h - to.GetPositionZ()) > 10.0f)
                continue;
            at.m_positionZ = h;
            PathGenerator path(p);
            path.CalculatePath(at.GetPositionX(), at.GetPositionY(), at.GetPositionZ(), to.GetPositionX(), to.GetPositionY(), to.GetPositionZ(), false);
            if (!(path.GetPathType() & PATHFIND_NORMAL) || (path.GetPathType() & (PATHFIND_INCOMPLETE | PATHFIND_NOPATH)) ||
                path.getPathLength() > g.from * 1.8f)
                continue;
            from = at;
            return true;
        }
        return false;
    }

    void Park(Player* p, uint32 spell, Position at, WorldObject* face, bool come = false)
    {
        uint32 const hero = p->GetGUID().GetCounter();
        SendHome(hero);
        uint32 display = g_display.count(hero) ? g_display[hero] : 0;
        if (!display)
            display = DisplayOf(spell);
        if (!display)
            return;
        float h = p->GetMap()->GetHeight(p->GetPhaseMask(), at.GetPositionX(), at.GetPositionY(), at.GetPositionZ() + 3.0f, true, 60.0f);
        if (h > INVALID_HEIGHT)
            at.m_positionZ = h;
        Position start = at;
        bool const runs = come && g.from > 0.0f && StartFrom(p, at, start);
        TempSummon* c = p->SummonCreature(MOUNT_ENTRY, start, TEMPSUMMON_TIMED_DESPAWN, g.minutes * MINUTE * IN_MILLISECONDS);
        if (!c)
            return;
        c->SetDisplayId(display);
        c->SetNativeDisplayId(display);
        c->SetReactState(REACT_PASSIVE);
        g_parked[hero] = { c->GetGUID(), p->GetMapId(), spell, false };
        Rename(c, NameOf(p, spell));
        if (runs)   // called like a horse in the wilds: it comes running from a little way off
        {
            c->SetWalk(false);
            c->GetMotionMaster()->MovePoint(1, at.GetPositionX(), at.GetPositionY(), at.GetPositionZ());
            g_parked[hero].coming = true;
        }
        else if (face)
            c->SetFacingToObject(face);
    }

    // a waiting mount walks up to its rider; false when it is too far away or has no way there
    bool ComeOver(Player* p, Creature* c, Position at)
    {
        if (!c->IsAlive() || !c->InSamePhase(p) || !c->IsWithinDist(p, 80.0f))
            return false;
        if (c->IsWithinDist(p, 5.0f))   // already at hand: it only turns to its rider
            return true;
        float h = p->GetMap()->GetHeight(p->GetPhaseMask(), at.GetPositionX(), at.GetPositionY(), at.GetPositionZ() + 3.0f, true, 60.0f);
        if (h > INVALID_HEIGHT)
            at.m_positionZ = h;
        PathGenerator path(c);
        path.CalculatePath(at.GetPositionX(), at.GetPositionY(), at.GetPositionZ(), false);
        if (!(path.GetPathType() & PATHFIND_NORMAL) || (path.GetPathType() & (PATHFIND_INCOMPLETE | PATHFIND_NOPATH)) ||
            path.getPathLength() > 150.0f)
            return false;
        c->SetWalk(false);
        c->GetMotionMaster()->MovePoint(1, at.GetPositionX(), at.GetPositionY(), at.GetPositionZ());
        return true;
    }

    void LoadNames(Player* p)
    {
        uint32 const hero = p->GetGUID().GetCounter();
        g_names.erase(hero);
        if (QueryResult r = CharacterDatabase.Query("SELECT `spell`, `name` FROM `character_parked_mount_names` WHERE `guid` = {}", hero))
            do
                g_names[hero][(*r)[0].Get<uint32>()] = (*r)[1].Get<std::string>();
            while (r->NextRow());
    }

    // high in the air on a flying mount: getting off would be a fall
    bool HighUp(Player* p)
    {
        if (!p->IsFlying())
            return false;
        float h = p->GetMap()->GetHeight(p->GetPhaseMask(), p->GetPositionX(), p->GetPositionY(), p->GetPositionZ(), true, 500.0f);
        return h <= INVALID_HEIGHT || p->GetPositionZ() - h > g.air;
    }

    // The client takes the mount off the rider by itself when he cancels its aura, before the realm has answered. Refused,
    // the rider flew on without a mount. He alone is told again what he sits on: nothing, then the mount, because the
    // client only acts on a value that changes.
    void ShowMountAgain(Player* p)
    {
        for (uint32 const display : { uint32(0), p->GetMountID() })
        {
            UpdateMask mask;
            mask.SetCount(PLAYER_END);
            mask.SetBit(UNIT_FIELD_MOUNTDISPLAYID);
            ByteBuffer block(64);
            block << uint8(UPDATETYPE_VALUES) << p->GetPackGUID() << uint8(mask.GetBlockCount());
            mask.AppendToPacket(&block);
            block << display;
            UpdateData update;
            update.AddUpdateBlock(block);
            WorldPacket packet;
            update.BuildPacket(packet);
            p->SendDirectMessage(&packet);
        }
    }
}

class ParkedMountsUnit : public UnitScript
{
public:
    ParkedMountsUnit() : UnitScript("ParkedMountsUnit", true, { UNITHOOK_ON_AURA_APPLY, UNITHOOK_ON_AURA_REMOVE }) { }

    void OnAuraApply(Unit* u, Aura* a) override
    {
        Player* p = u ? u->ToPlayer() : nullptr;
        if (!p || !a || !IsMount(a->GetSpellInfo()))
            return;
        uint32 const hero = p->GetGUID().GetCounter();
        if (g_byClick.count(hero))
            return;                              // g_riding holds the mount's own spell (Ride)
        g_riding[hero] = a->GetId();
        if (!Eligible(p))
            return;
        g_pending.push_back({ hero, a->GetId(), true, p->GetPosition() });   // taken off next tick: not inside its own apply
    }

    void OnAuraRemove(Unit* u, AuraApplication* app, AuraRemoveMode mode) override
    {
        Player* p = u ? u->ToPlayer() : nullptr;
        if (!p || !app || !IsMount(app->GetBase()->GetSpellInfo()))
            return;
        uint32 const hero = p->GetGUID().GetCounter();
        if (g_quiet.count(hero) || g_byClick.count(hero) || mode == AURA_REMOVE_BY_DEATH || !Eligible(p))
            return;
        // left standing as the mount that was called, not as its flying or ground version
        auto const it = g_riding.find(hero);
        g_pending.push_back({ hero, it != g_riding.end() ? it->second : app->GetBase()->GetId(), false, p->GetPosition() });
    }
};

// calling takes no time: the mount spell's cast is stopped before its cast bar and the mount comes at once
class ParkedMountsSpell : public AllSpellScript
{
public:
    ParkedMountsSpell() : AllSpellScript("ParkedMountsSpell", { ALLSPELLHOOK_CAN_PREPARE }) { }

    bool CanPrepare(Spell* spell, SpellCastTargets const* /*targets*/, AuraEffect const* /*triggeredByAura*/) override
    {
        Player* p = spell && spell->GetCaster() ? spell->GetCaster()->ToPlayer() : nullptr;
        if (!p || !IsMount(spell->GetSpellInfo()) || spell->GetTriggeredCastFlags() != TRIGGERED_NONE || p->IsMounted() ||
            g_byClick.count(p->GetGUID().GetCounter()) || !Eligible(p) || !p->IsOutdoors())
            return true;
        g_pending.push_back({ p->GetGUID().GetCounter(), spell->GetSpellInfo()->Id, true, p->GetPosition() });
        return false;
    }
};

class ParkedMountsWorld : public WorldScript
{
public:
    ParkedMountsWorld() : WorldScript("ParkedMountsWorld") { }

    void OnAfterConfigLoad(bool /*reload*/) override
    {
        g.on = sConfigMgr->GetOption<bool>("ParkedMounts.Enable", true);
        g.minutes = std::max<uint32>(1, sConfigMgr->GetOption<uint32>("ParkedMounts.Minutes", 30));
        g.range = sConfigMgr->GetOption<float>("ParkedMounts.Range", 250.0f);
        g.air = sConfigMgr->GetOption<float>("ParkedMounts.AirHeight", 4.0f);
        g.from = sConfigMgr->GetOption<float>("ParkedMounts.CallDistance", 30.0f);
        g.whistle = sConfigMgr->GetOption<bool>("ParkedMounts.Whistle", true);
        g.whistleSound = sConfigMgr->GetOption<uint32>("ParkedMounts.WhistleSound", 3980);
        g.whistleEmote = sConfigMgr->GetOption<uint32>("ParkedMounts.WhistleEmote", 463);
        g.whistleVisual = sConfigMgr->GetOption<uint32>("ParkedMounts.WhistleSpellVisual", 0);
    }

    void OnUpdate(uint32 diff) override
    {
        std::vector<Pending> todo;
        todo.swap(g_pending);
        // a shell and its version in one tick are one call: the first spell counts, nothing of it is left standing
        std::unordered_map<uint32, uint32> called;
        for (Pending const& d : todo)
            if (d.call)
                called.try_emplace(d.hero, d.spell);
        std::unordered_set<uint32> done;
        for (Pending& d : todo)
        {
            if (auto first = called.find(d.hero); first != called.end())
            {
                if (!d.call || !done.insert(d.hero).second)
                    continue;
                d.spell = first->second;
            }
            Player* p = ObjectAccessor::FindPlayerByLowGUID(d.hero);
            if (!p || !p->IsInWorld())
                continue;
            if (d.call)
            {
                if (p->HasAuraType(SPELL_AURA_MOUNTED))   // got on by a way the cast hook did not see: off again
                {
                    g_display[d.hero] = p->GetMountID();
                    g_quiet.insert(d.hero);
                    p->RemoveAurasByType(SPELL_AURA_MOUNTED);
                    g_quiet.erase(d.hero);   // whatever the removal did, the next one is the rider's
                }
                else
                    g_display[d.hero] = DisplayOf(d.spell);
                // the hunter's whistle: his Call Pet sound (PetCall, 3980) and a raised hand; CoA's spell visuals for
                // Call Pet show other effects, so sound and gesture are played by themselves
                if (g.whistle)
                {
                    if (g.whistleSound)
                        p->PlayDistanceSound(g.whistleSound);
                    if (g.whistleEmote)
                        p->HandleEmoteCommand(g.whistleEmote);
                    if (g.whistleVisual)
                        p->SendPlaySpellVisual(g.whistleVisual);
                }
                // the same mount waits in sight: it trots over from where it stands. Only .mount home and the add-on's
                // button send it away. Another mount, or one too far off or out of reach, comes as a new one.
                Position const side = p->GetNearPosition(3.0f, -float(M_PI) / 2.0f);   // to the right hand
                auto pk = g_parked.find(d.hero);
                Creature* standing = pk != g_parked.end() && pk->second.spell == d.spell && pk->second.map == p->GetMapId() ?
                    ObjectAccessor::GetCreature(*p, pk->second.mount) : nullptr;
                if (standing && ComeOver(p, standing, side))
                    pk->second.coming = true;
                else
                    Park(p, d.spell, side, p, true);
            }
            else
                Park(p, d.spell, d.at, nullptr);
        }
        // every half second: a mount that came running and stopped turns to its rider; every two, a mount far from its
        // rider or left in another land goes home
        if ((g_tick += diff) < 500)
            return;
        static uint32 rounds = 0;
        g_tick = 0;
        for (auto& [hero, pk] : g_parked)
            if (pk.coming)
                if (Player* p = ObjectAccessor::FindPlayerByLowGUID(hero))
                    if (Creature* c = ObjectAccessor::GetCreature(*p, pk.mount); c && c->movespline->Finalized())
                    {
                        c->SetFacingToObject(p);
                        pk.coming = false;
                    }
        if (++rounds % 4)
            return;
        std::vector<uint32> gone;
        for (auto const& [hero, pk] : g_parked)
        {
            Player* p = ObjectAccessor::FindPlayerByLowGUID(hero);
            Creature* c = p ? ObjectAccessor::GetCreature(*p, pk.mount) : nullptr;
            if (!p || !c || p->GetMapId() != pk.map || !c->IsWithinDist2d(p, g.range))
                gone.push_back(hero);
        }
        for (uint32 hero : gone)
            SendHome(hero);
    }
};

class ParkedMountsPlayer : public PlayerScript
{
public:
    ParkedMountsPlayer() : PlayerScript("ParkedMountsPlayer", { PLAYERHOOK_ON_LOGIN, PLAYERHOOK_ON_LOGOUT,
                                                                 PLAYERHOOK_ON_BEFORE_SEND_CHAT_MESSAGE }) { }

    // AFK Roleplay's add-on asks the name of a creature it meets: answered here when it is a mount
    void OnPlayerBeforeSendChatMessage(Player* p, uint32& type, uint32& lang, std::string& msg) override
    {
        if (lang != LANG_ADDON || type != CHAT_MSG_WHISPER || !p || g_parked.empty())
            return;
        if (msg.compare(0, 11, "PMOUNT\twho\t") == 0)
        {
            if (uint64 raw = std::strtoull(msg.c_str() + 11, nullptr, 16))
                TellOwner(p, ObjectGuid(raw));
            return;
        }
        if (msg.compare(0, 9, "AFKRP\tnm\t") != 0)
            return;
        uint64 raw = std::strtoull(msg.c_str() + 9, nullptr, 16);
        if (Creature* c = raw ? ObjectAccessor::GetCreature(*p, ObjectGuid(raw)) : nullptr)
            if (c->GetEntry() == MOUNT_ENTRY)
                TellName(p, c);
    }

    void OnPlayerLogin(Player* p) override { LoadNames(p); }

    void OnPlayerLogout(Player* p) override
    {
        uint32 const hero = p->GetGUID().GetCounter();
        SendHome(hero);
        g_riding.erase(hero);
        g_display.erase(hero);
        g_names.erase(hero);
    }
};

// no getting off high in the air: the client asks first (cancel the aura, or the mount)
class ParkedMountsServer : public ServerScript
{
public:
    ParkedMountsServer() : ServerScript("ParkedMountsServer", { SERVERHOOK_CAN_PACKET_RECEIVE }) { }

    bool CanPacketReceive(WorldSession* session, WorldPacket const& packet) override
    {
        uint16 const op = packet.GetOpcode();
        if (!g.on || (op != CMSG_CANCEL_MOUNT_AURA && op != CMSG_CANCEL_AURA) || !session || session->IsBot())
            return true;
        Player* p = session->GetPlayer();
        if (!p || !p->IsMounted())
            return true;
        if (op == CMSG_CANCEL_AURA)
        {
            WorldPacket w(packet);
            w.rpos(0);
            uint32 spell = 0;
            try { w >> spell; } catch (...) { return true; }
            if (!IsMount(sSpellMgr->GetSpellInfo(spell)))
                return true;
        }
        if (!HighUp(p))
            return true;
        if (op == CMSG_CANCEL_AURA && p->GetMountID())
            ShowMountAgain(p);
        ChatHandler(session).SendNotification("You can't get off your mount up here. Land first.");
        return false;
    }
};

// back in the saddle: the rider's own mount, out of combat, close by
static void Ride(Player* p, Creature* c)
{
    uint32 const hero = p->GetGUID().GetCounter();
    auto it = g_parked.find(hero);
    if (it == g_parked.end() || it->second.mount != c->GetGUID())
    {
        std::string owner = "someone else";
        if (Player* o = ObjectAccessor::FindPlayerByLowGUID(OwnerOf(c->GetGUID())))
            owner = o->GetName();
        ChatHandler(p->GetSession()).PSendSysMessage("{} belongs to {}.", c->GetName(), owner);
        return;
    }
    if (!p->IsWithinDistInMap(c, 6.0f))
    {
        LOG_INFO("module", "Parked Mounts: {} clicked their mount from too far ({:.1f} yards).", p->GetName(), p->GetDistance(c));
        return;
    }
    if (p->IsInCombat())
    {
        ChatHandler(p->GetSession()).SendNotification("You can't mount in combat.");
        return;
    }
    uint32 const spell = it->second.spell;
    Position const stood = c->GetPosition();
    g_display[hero] = c->GetDisplayId();
    c->DespawnOrUnsummon();
    g_parked.erase(it);
    g_byClick.insert(hero);
    SpellCastResult r = p->CastSpell(p, spell, TriggerCastFlags(TRIGGERED_CAST_DIRECTLY | TRIGGERED_IGNORE_SPELL_AND_CATEGORY_CD |
                                                                TRIGGERED_IGNORE_POWER_AND_REAGENT_COST));
    LOG_INFO("module", "Parked Mounts: {} gets on their mount (spell {}): result {}.", p->GetName(), spell, uint32(r));
    g_byClick.erase(hero);   // the cast is done, version and all
    g_riding[hero] = spell;
    if (r != SPELL_CAST_OK)
    {
        Park(p, spell, stood, nullptr);   // could not get on (indoors, shapeshifted...): it stays
    }
}

// the mount is a "spell click" creature, so the client shows the get-on cursor (as on seats of a vehicle) over it
class npc_parked_mount : public CreatureScript
{
public:
    npc_parked_mount() : CreatureScript("npc_parked_mount") { }

    struct npc_parked_mountAI : public CreatureAI
    {
        npc_parked_mountAI(Creature* c) : CreatureAI(c) { }
        void UpdateAI(uint32 /*diff*/) override { }
        void OnSpellClick(Unit* clicker, bool& result) override
        {
            LOG_INFO("module", "Parked Mounts: a click on {} by {}.", me->GetName(), clicker ? clicker->GetName() : "nobody");
            if (Player* p = clicker ? clicker->ToPlayer() : nullptr)
                Ride(p, me);
            result = true;
        }
    };

    CreatureAI* GetAI(Creature* c) const override { return new npc_parked_mountAI(c); }

    bool OnGossipHello(Player* p, Creature* c) override   // right-click where the client talks instead of clicking
    {
        LOG_INFO("module", "Parked Mounts: {} talks to {}.", p->GetName(), c->GetName());
        CloseGossipMenuFor(p);
        Ride(p, c);
        return true;
    }
};

class ParkedMountsCommands : public CommandScript
{
public:
    ParkedMountsCommands() : CommandScript("ParkedMountsCommands") { }

    ChatCommandTable GetCommands() const override
    {
        static ChatCommandTable mount = { { "name", HandleName, SEC_PLAYER, Console::No },
                                          { "home", HandleHome, SEC_PLAYER, Console::No } };
        static ChatCommandTable root = { { "mount", mount } };
        return root;
    }

    // .mount home: the mount left standing goes home
    static bool HandleHome(ChatHandler* handler)
    {
        uint32 const hero = handler->GetSession()->GetPlayer()->GetGUID().GetCounter();
        if (!g_parked.count(hero))
        {
            handler->SendSysMessage("No mount of yours is waiting anywhere.");
            return true;
        }
        SendHome(hero);
        handler->SendSysMessage("Your mount trots off home.");
        return true;
    }

    // .mount name <name>: names the mount you ride or the one you left standing; without a name the name goes
    static bool HandleName(ChatHandler* handler, Optional<Tail> text)
    {
        Player* p = handler->GetSession()->GetPlayer();
        uint32 const hero = p->GetGUID().GetCounter();
        uint32 spell = 0;
        if (p->IsMounted() && g_riding.count(hero))
            spell = g_riding[hero];
        else if (auto it = g_parked.find(hero); it != g_parked.end())
            spell = it->second.spell;
        else if (g_riding.count(hero))
            spell = g_riding[hero];
        if (!spell)
        {
            handler->SendSysMessage("Ride your mount, or stand by it, and name it then.");
            return true;
        }
        std::string name;
        for (char ch : (text ? std::string(*text) : std::string()))
            if (std::isalpha(static_cast<unsigned char>(ch)) || ch == ' ' || ch == '\'' || ch == '-' || (static_cast<unsigned char>(ch) & 0x80))
                name += ch;
        while (!name.empty() && name.back() == ' ')
            name.pop_back();
        while (!name.empty() && name.front() == ' ')
            name.erase(name.begin());
        if (name.size() > 24)
            name.resize(24);
        if (name.empty())
        {
            g_names[hero].erase(spell);
            CharacterDatabase.Execute("DELETE FROM `character_parked_mount_names` WHERE `guid` = {} AND `spell` = {}", hero, spell);
            handler->SendSysMessage("Your mount has no name now.");
        }
        else
        {
            g_names[hero][spell] = name;
            std::string esc = name;
            CharacterDatabase.EscapeString(esc);
            CharacterDatabase.Execute("REPLACE INTO `character_parked_mount_names` (`guid`, `spell`, `name`) VALUES ({}, {}, '{}')", hero, spell, esc);
            handler->PSendSysMessage("Your mount is called {} now.", name);
        }
        if (auto it = g_parked.find(hero); it != g_parked.end() && it->second.spell == spell)
            if (Creature* c = ObjectAccessor::GetCreature(*p, it->second.mount))
                Rename(c, NameOf(p, spell));
        return true;
    }
};

void AddSC_parked_mounts()
{
    new ParkedMountsUnit();
    new ParkedMountsWorld();
    new ParkedMountsSpell();
    new ParkedMountsPlayer();
    new ParkedMountsServer();
    new npc_parked_mount();
    new ParkedMountsCommands();
}
