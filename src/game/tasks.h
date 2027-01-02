#pragma once

// Tasks and quests as the client knows them (CTaskManager): the active tasks
// (OP_TaskDescription @0x4812b0 and OP_TaskActivity @0x481550 per element),
// the completed list (OP_CompletedTasks @0x480c50) and a completed task's
// history (OP_TaskHistoryReply @0x480ac0), the offers of a task giver
// (OP_TaskSelectWindow / OP_SharedTaskSelectWindow, CTaskSelectWnd_ReadTaskSelectPacket
// @0x76bda0) and the element descriptions (CTaskManager::GetElementDescription
// @0x4800c0). Pure state; the packets are handled in connection/game_connection_progress.cpp.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "net/task_records.h"

namespace hailstone::game {

class EqStrings;

struct TaskPointChanges {
    std::int64_t balance = 0, earned = 0;
};

struct TaskState {
    std::optional<TaskPointChanges> point_changes;
    std::uint32_t shared_assignment_revision = 0;
    std::vector<Task> tasks;              // active, in arrival order
    std::vector<CompletedTask> completed; // OP_CompletedTasks (the 50 most recent)
    std::optional<TaskOffers> offers;     // an open task select window
    // OP_TaskHistoryReply by history index (CTaskManager +0x74388 QuestHistoryEntries, their +0x3be1
    // bElementsReceived): kept until the next OP_CompletedTasks empties them (CTaskManager_ClearAllTaskEntries).
    std::map<std::uint32_t, std::vector<TaskElement>> history;
    // Bumped where the original marks the task window for a rebuild (0x76ff50: OP_TaskDescription,
    // OP_TaskActivity, OP_CancelTask, OP_CompletedTasks, entering a zone).
    std::uint32_t revision = 0;
    std::int64_t request_timer_until_ms = 0; // OP_TaskRequestTimer: no new shared task requests before this
    std::vector<std::string> shared_members; // OP_SharedTaskMemberList / MemberChange: the shared task's members
    std::string shared_leader;               // the member the list flags as leader (STPR_Leader), "" none
    std::map<std::string, std::uint32_t, std::less<>> shared_member_templates;

    Task* find(std::uint32_t type, std::uint32_t sequence);
    const Task* find(std::uint32_t type, std::uint32_t sequence) const;
    const Task* find_id(std::uint32_t task_id) const;
    // OP_TaskDescription: a task (re)described; replaces the one in its slot and clears its elements
    // when the task changed or the packet opens the window. A slot outside the original's table (task_slot_valid:
    // types 0 and 1 slot 0, types 2 and 3 slots 0..28) is dropped and gives nullptr.
    Task* describe(Task t);
    // OP_TaskActivity: one element of the task in (type, sequence) whose id matches. A task keeps at most
    // kMaxTaskElements elements; a new activity id past that is dropped.
    bool update_element(std::uint32_t type, std::uint32_t sequence, std::uint32_t task_id, TaskElement e);
    // OP_CancelTask from the server: the task in that slot is gone.
    bool remove(std::uint32_t type, std::uint32_t sequence);
};

// CTaskManager::GetElementDescription: the server's description, else the element type's template
// (the original's table at 0xabf484: eqstr with and without a target), with %1 the goal count, %2 the
// target name, %3 the items, %4 the spell names, %5 the skill names (";"-separated ids joined with
// " or "). `spell_name` gives a spell's name (empty when unknown).
std::string element_description(const TaskElement& e, const EqStrings& strings,
                                const std::function<std::string(std::uint32_t)>& spell_name);

// The description a task window shows (0x481960, which CTaskWnd_BuildTaskDetailsSTML runs once on a
// task's description): text in "[n,m,...,text]" markers shows only while the elements n, m, ... (1-based activity
// numbers, each 1..20) all exist (type not 0 or -1) and are not all done; a marker without numbers ("[text]") never
// shows; text outside markers always shows. Then each "%N" (N = 20 down to 1, the first occurrence) becomes element
// N's description (`element_text`) when the element exists. At most 4000 characters.
std::string task_description_text(const Task& task, const std::function<std::string(const TaskElement&)>& element_text);

} // namespace hailstone::game

