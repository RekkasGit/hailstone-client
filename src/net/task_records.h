#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace hailstone::game {

// Task types (EQEmu TaskType; the original's CTaskManager keeps one task, one shared task and the quests).
inline constexpr std::uint32_t kTaskTypeTask = 0, kTaskTypeShared = 1, kTaskTypeQuest = 2;
// Elements one task keeps. The original files them in 20 slots by activity id (EQEmu's MAXACTIVITIESPERTASK);
// Hailstone keeps them by id and allows more, as decode_task_select's kMaxOfferElements does, but not without bound.
inline constexpr std::size_t kMaxTaskElements = 256;
// The shared task's member list kept: far above any shared task's size (EQEmu sets a task's maximum per task,
// raid-sized at most); additions past it are dropped against a flood. The original's list has no limit of its own
// that is known (docs/unknowns.md).
inline constexpr std::size_t kSharedTaskMembersKept = 1024;

// One objective (activity / element).
struct TaskElement {
    std::uint32_t activity_id = 0;
    std::uint32_t step = 0;          // list_group: the window's step (CTaskElement +0xd0 ElementGroup)
    bool hidden = true;              // sent "short" (not unlocked yet: shown as ? ? ?; type -1)
    std::int32_t type = 0;           // CTaskElement +0 (EQEmu TaskActivityType): 1 deliver, 2 kill, 3 loot, 4 speak,
                                     // 5 explore, ...; 0 none, -1 not unlocked yet
    bool optional = false;
    std::string target_name;         // "|"-free name text the server builds
    std::string item_list;
    std::int32_t goal_count = 0;
    std::string skill_list;          // ";"-separated skill ids, "-1" none
    std::string spell_list;          // ";"-separated spell ids, "0" none
    std::string zones;               // ";"-separated zone ids ("" all; +0x48 ZoneID)
    std::string target_zones;        // the second zone list (+0x88 TargetZoneID): where the compass looks
    std::int32_t dz_switch = 0;
    std::string description;         // the server's override, else built from the type
    std::int32_t done_count = 0;
    bool done() const { return !hidden && done_count >= goal_count; }
};

struct Task {
    std::uint32_t sequence = 0;      // the slot (0 for the task / shared task, the quest index)
    std::uint32_t type = kTaskTypeQuest;
    std::uint32_t task_id = 0;
    std::string title;
    std::uint32_t duration = 0;      // seconds, 0 none (then duration_code: 1 short, 2 medium, 3 long)
    std::uint32_t duration_code = 0;
    std::uint32_t elapsed = 0;       // seconds since accepted when the description came (RoF2 sends elapsed time)
    std::int64_t received_ms = 0;    // when (the client's clock, for counting down)
    std::string description;
    bool has_rewards = false;
    std::uint32_t coin_reward = 0;   // copper
    bool xp_reward = false, faction_reward = false;
    std::string reward;              // the reward text
    std::string reward_link;         // the reward's item link (RoF2 link format)
    std::uint32_t points = 0;
    std::uint32_t reward_type = 0;   // CTaskEntry +0x2c3c PointType
    bool open_window = false;
    bool monster_templates_locked = false;
    bool reward_set = false;         // the trailer's byte (+0x3bf9 bHasRewardSet): Preview Reward is enabled
    std::map<std::uint32_t, TaskElement> elements; // by activity id
};

struct CompletedTask {
    std::uint32_t task_id = 0;
    std::string title;
    std::uint32_t completed_time = 0; // unix time
};

// One offer in the task select window.
struct TaskOffer {
    std::uint32_t task_id = 0;
    float reward_multiplier = 1.0f;
    std::uint32_t duration = 0, duration_code = 0;
    std::string title;
    std::string description;
    bool reward_preview = false;
    std::vector<TaskElement> elements; // the initially active elements (activity_id = the element index)
};

struct TaskOffers {
    std::uint32_t type = kTaskTypeQuest; // the selection's type (1: shared, answered with OP_SharedTaskAcceptNew)
    std::uint32_t giver_id = 0;          // the task giver's spawn id
    bool shared = false;                 // came as OP_SharedTaskSelectWindow
    std::vector<TaskOffer> offers;
    // CTaskSelectWnd's selected row (Hailstone keeps it with the offers, so a script's Accept takes what the window
    // shows, or the first offer with no UI). A new offer list starts at its first row.
    int selected = 0;
};

struct TaskHistory {
    std::uint32_t index = 0; // the completed list index the client asked about
    std::vector<TaskElement> elements;
};

} // namespace hailstone::game
