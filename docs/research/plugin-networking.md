# Plugin networking (proposal)

A way for a plugin to share data with the plugins on the player's other Hailstone clients, and to ask them questions.
A proposal, not built; tracked in [todo.md](../todo.md). Every name in the code below is proposed.

- Related: [plugins.md](../plugins.md) "Actors" (the scripts' messages and the network they share) and "Versioned host
  services", [commands.md](../commands.md) "Broadcast commands".
- Code it builds on: `net/actor_mesh.h` (the mesh), `net/actor_bus.h` (calls and replies), `platform/zmq_pubsub.h`.

## In short

- Plugins **provide** values, which the host asks them for on an interval, and **publish** events. Any plugin can
  **subscribe**, read the **latest** value of a character from memory, or be called when something arrives.
- Plugins **ask** a character's plugin a question and get exactly one result: the answer, or why there is none, a
  timeout included.
- A plugin's calls mean its own data unless it names another plugin.
- It runs over the two sockets each client already has. No plugin, topic or question opens another.
- Once warm, sharing values makes no allocations of ours: they are written into, compared in and read from buffers that
  stay.

## What there is today

| | Reaches | Good for | Why it is not enough |
|---|---|---|---|
| `services` (SDK) | Add-ons in the same client | A request answered at once, as text | Never leaves the client |
| `ucs` (SDK) | Other players, through the chat server | Short lines between players | 180 printable bytes, rate limited, public |
| Actors | Scripts on the player's clients | Messages and calls | Lua only; keeps no values; a call nobody answers waits without end |
| `/hsbc` | The player's clients | Running a command | Carries commands, not data |
| `tcp_open`, `ws_open` (SDK) | A server | A service of its own | Needs the `net` permission, and each plugin would build its own network |

## Scope

**In:** compiled plugins through the SDK (C, with a C++ wrapper), and the same calls for Lua scripts.

**Out:**

- **E3Next.** It keeps its own NetMQ network. Its data already sits in C# memory, and moving it here would cross
  between C# and C++ on every read for no gain. Other plugins do not see E3's data through this. Should one ever need
  a value, E3 can provide that one.
- **C# plugins in HSMono.** To the host they are all one plugin, HSMono, so they would share its name. Giving each its
  own is work for when one needs it.
- **Other computers.** The mesh is loopback only.
- **Clients before this.** They do not take part: see "Older clients".

## Sockets

Each client already has one publishing and one subscribing ZeroMQ socket, and its subscribing socket is connected to
every other client. Connections are cheap; sockets are not, so plugins add none.

| Per client | Today | With this |
|---|---|---|
| Publishing sockets | 1 | 1 |
| Subscribing sockets | 1 | 1 |
| Listening ports | 1 | 1 |
| Network threads | 1 | 1 |
| Connections with 20 clients | 19 out, 19 in | the same |

(There is also an in-process pair that only wakes the network thread. It stays as it is.)

- **Publishing** hands the bytes to the network thread, which sends them on the existing publishing socket.
- **Subscribing** adds a topic filter to the existing subscribing socket. ZeroMQ filters at the sender, so a client is
  not sent topics it did not ask for.
- **A new client** is connected to on the existing socket, as now.

A second socket pair for plugins was considered and rejected. It would double the connections and save two bytes of
topic; the plugin's name has to be in the topic either way.

### Topics on the wire

| Topic | Carries |
|---|---|
| `a`, `u<uuid>`, `c` | As today: actors to all, actors to one client, broadcast commands |
| `p/<plugin>/<topic>` | New: what a plugin provides and publishes |
| `q<uuid>` | New: questions and answers for one client |

The `p/` is needed. ZeroMQ matches a filter against the start of a topic, and today's filters are as short as `a` and
`c`: a bare plugin topic `casting` would reach every client as a broadcast command's topic does, and land among the
actors' messages.

Plugins never see these. They write `me/mana`; the host adds the front and takes it off again.

## Names

- **A plugin's name** is its file name, in any case. A script's is `lua:<script>`, as its actors' mailboxes are named,
  so a script cannot pass for a plugin of the same name.
- **The sender is the host's to say.** Each message carries the plugin, character and server, filled in by the client
  that sends it. A plugin can read and ask any other, and publishes and answers only as itself.
- **Topics and questions** are letters, digits, `_`, `-`, `.` and `/`, in any case, at most 64 bytes.
- **A subscription** to a name that ends in `/` takes everything under it. Any other takes that topic alone: `me/mana`
  does not bring `me/manaregen`, though ZeroMQ's filter would, so the host checks again.
- **Only the same server.** Characters are those on the same server as this one, as with `/hsbc`.

## Sharing data

### Kept values and events

| | Kept value | Event |
|---|---|---|
| For | State: mana, target, what is being cast | Something that happened |
| Sent with | `Provide` | `Publish` |
| A client that starts later | Gets it within one interval | Does not |
| `Latest` | Finds it | Does not |
| A subscriber's function runs | When the value changes | Each time |

Either can be up to 16 MB, as all the mesh carries. How large a value is, and how often it goes out, is the sender's to
decide: the mesh sends what it is given and has no rules by size. A large value wants a long interval, or is asked for
when it is needed ("Asking").

### Providing a value

A plugin does not publish its state every frame. It gives the host a function and an interval, and the host calls it
when the value is due:

```cpp
// Every 250 ms: write the value into the host's buffer.
hs::mesh::Provide("me/mana", 250, [](hs::mesh::Buffer& out) {
    const auto me = hs::GetPlayer();
    if (!me || me->max_mana == 0) return false; // nothing to say now
    const uint32_t percent = 100 * me->cur_mana / me->max_mana;
    out.Copy(&percent, sizeof percent);
    return true;
});
```

A value is bytes, and `Copy` is how they are written. For text there is a helper, `Format`, which saves the plugin a
buffer of its own to print into:

```cpp
out.Format("%u", percent); // the text "85" in place of the number's four bytes
```

Text suits a value that a Lua script will read, or that is shown as it is.

- **`Copy(data, size)`** adds bytes the plugin has: a number, a struct, JSON, a format of its own. **`Format`** adds
  text as `printf` makes it. Both add to the end, so a value can be written in parts.
- **The buffer is the host's**, and stays. The plugin makes no string of its own.
- **It grows as it is written to.** When a value needs more room, the host enlarges the buffer there and then, with
  what is already in it, and keeps it at that size. The function runs once and never deals with the size.
- **`false`** means no value this time. The last one stays, and its age climbs. An empty value is a value: `true`, with
  nothing written.
- **The interval** is the plugin's choice for each topic, 10 ms or more: short for health, long for what a bag holds or
  a large block of JSON. Between calls the plugin does no work at all.

What the function writes is sent, each time. The host does not weigh it or hold it back.

**When it cannot wait** for the interval, `Update` calls the function and sends the value now. The interval starts again
from there:

```cpp
hs::mesh::Provide("me/target", 1000, WriteTarget); // once, in InitializePlugin

hs::mesh::Update("me/target"); // the target just changed
```

`Provide` is the one way to share state and `Publish` is for events alone, so there is no choosing between them.

### When a kept value is sent

A provided value is sent at its interval, and at once on an `Update`. That is the whole rule: the sender sets the pace,
and the mesh sends what it is given, changed or not.

Sending an unchanged value again is not waste. It does four jobs:

- **Age.** A reader knows whether the value is still being looked after.
- **Late joiners.** A client that starts, or subscribes, has the value within one interval.
- **Loss.** What a client missed while it was stuck comes again.
- **A hung client.** The sending is done from the client's frame, so it stops when the client does.

So the interval is a trade the sender makes: a longer one sends less, and a late joiner waits longer.

The cost is one message for each value and interval, to each client that subscribed. For one client among twenty, each
giving ten values and reading everyone's:

| Interval | Values it gives a second | Messages it receives a second |
|---|---|---|
| 1 second | 10 | 190 |
| 250 ms | 40 | 760 |

A block of 200 KB from each of the others is 3.8 MB a second for it to receive when given every second, and 0.4 MB when
given every ten.

One "still publishing" message a second for each plugin was considered instead. It is less traffic but worse: it also
vouches for values the plugin has stopped giving and for changes that were lost, and late joiners need a request of
their own. Holding back unchanged or large values was considered too, and left out: pace is the sender's.

### Age

`age_ms` is the time since the plugin last gave the value, changed or not.

- **Provided on an interval:** at most the interval, even for a value that has not changed in ten minutes. A reader
  allows for it, with room for a message or two that come late: three seconds for a value given every 250 ms, half a
  minute for one given every ten seconds. A plugin documents the interval with the topic.
- **The plugin stopped, or its client hangs:** it climbs.

It is sent as a duration, never as a time of day, so nothing depends on clocks.

Age does not say whether a value changed: it starts again each time the same value is given. That is the version's job.

### Version: has it changed?

A value may be a block of JSON that takes work to parse. `version` is a number that is new each time the value changes,
and stays when the same value comes again. A reader keeps the version it last parsed and parses again only when it
differs:

```cpp
static uint64_t parsed = 0; // no value has version 0

hs::mesh::Latest("toon01", "me/bags", [](const hs::mesh::Message& m) {
    if (m.version == parsed) return; // the same bytes as last time
    parsed = m.version;
    ParseBags(m.data);
});
```

- **Nothing is copied.** Given a function in place of a buffer, `Latest` lends the value where it lies, as `LatestAll`
  does, so asking about a large value that has not changed costs the lookup alone.
- **It is this client's number,** counted over all values it receives, so it never comes twice: not for another
  character, nor for the same one after a restart. Only whether two are equal has a meaning.
- **Or be called.** A subscriber's function runs only when the value changes, so parsing there needs no version:

  ```cpp
  hs::mesh::Subscribe("me/bags", [](const hs::mesh::Message& m) { ParseBags(m.data); });
  ```

The client that receives a value compares its bytes with what it has. JSON whose keys come in a different order, or
that holds the time of day, is a new value each time, so a plugin writes its keys in a fixed order and leaves such
fields out.

### When a value goes away

- its plugin withdraws it or unloads;
- its character logs out, or another logs in on that client;
- its client closes or crashes: within a second or two, when the mesh notices.

### Reading is cheap

`Latest` looks in this client's memory, sends nothing, and writes the value into a buffer the caller gives, or lends it
to a function. It can be called each frame, for anyone: a character who is offline is the same lookup, which finds
nothing. It needs a subscription that covers the topic, since that is what brings the data here.

`LatestAll` calls a function for every character that has the value, this client's own included, so a plugin needs no
list of who is online. The function is given pointers into the host's memory, good until it returns: nothing is copied.

### Allocations

Values move many times a second in every client, so the usual path must not allocate once each buffer has reached its
size:

| Step | Where the bytes are |
|---|---|
| The plugin gives a value | Written into the value's own buffer in the host |
| To the network thread | Added to one long buffer, which the two threads exchange and reuse |
| The topic's text | Made once, when the topic is first used |
| Received | Written into that character's own buffer for the value, over an older one not yet taken |
| The same bytes as before | Only the age is set: no new version, no function called |
| Into the frame | The two buffers of each changed value change places |
| A subscriber's function, `LatestAll` | Pointers to that buffer |
| `Latest` | Copied into the caller's buffer, or a pointer for its function; names are looked up without making a string |

What still allocates:

- **The first use** of a topic, character or subscription, and a value that outgrows its buffer.
- **ZeroMQ**, once for each message sent whose body is over 33 bytes, which these are. The one copy is shared by all its
  subscribers.
- **Questions and answers.** They are rare beside values, and use the actors' code as it is.
- **Lua**, which makes a string of each value it reads. Its host side does not.

Today's path is not enough for this: each message received makes a string for its topic and a vector for each of its
parts, and waits in a list of vectors. That is fine for the odd command. The plugins' messages get a path of their own
beside it, and the actors and broadcast commands stay as they are.

### C++ example

`BoxStatus` shares two values, one written with `Copy` and one with `Format`, and can call for help:

```cpp
#include "hailstone_plugin.hpp"

HAILSTONE_PLUGIN

// Copy: a number, as its bytes.
static bool Mana(hs::mesh::Buffer& out) {
    const auto me = hs::GetPlayer();
    if (!me || me->max_mana == 0) return false;
    const uint32_t percent = 100 * me->cur_mana / me->max_mana;
    out.Copy(&percent, sizeof percent);
    return true;
}

// Format: text.
static bool Target(hs::mesh::Buffer& out) {
    const auto me = hs::GetPlayer();
    if (!me) return false;
    if (const auto target = hs::GetSpawn(me->target_id))
        out.Format("%s (level %u)", target->display_name, target->level);
    return true; // with no target nothing is written: an empty value
}

HAILSTONE_API void InitializePlugin(void) {
    hs::mesh::Provide("me/mana", 250, Mana);
    hs::mesh::Provide("me/target", 1000, Target);
    hs::AddCommand("/needheal", [](const char* why) { hs::mesh::Publish("event/needheal", why); });
}
```

`BoxWatch` reads another plugin's data, so it names it:

```cpp
#include <cstring>
#include "hailstone_plugin.hpp"

HAILSTONE_PLUGIN

// Written with Copy: copied back into the same type, once the size is right.
static void ShowMana(const hs::mesh::Message& m) {
    uint32_t percent = 0;
    if (m.age_ms > 3000 || m.data.size() != sizeof percent) return;
    std::memcpy(&percent, m.data.data(), sizeof percent);
    WriteChatf("%s: %u%% mana", m.character.data(), percent);
}

// Written with Format: text, which ends in NUL and can be used as it is.
static void OnTarget(const hs::mesh::Message& m) {
    WriteChatf("%s's target: %s", m.character.data(), m.data.empty() ? "none" : m.data.data());
}

static void OnNeedHeal(const hs::mesh::Message& m) {
    WriteChatf("%s needs a heal: %s", m.character.data(), m.data.data());
}

HAILSTONE_API void InitializePlugin(void) {
    hs::mesh::Subscribe("me/mana", "boxstatus");                // for LatestAll
    hs::mesh::Subscribe("me/target", OnTarget, "boxstatus");    // called when it changes
    hs::mesh::Subscribe("event/needheal", OnNeedHeal, "boxstatus");
    hs::AddCommand("/boxmana", [](const char*) { hs::mesh::LatestAll("me/mana", ShowMana, "boxstatus"); });
}
```

What a function is given are views into the host's memory, good until it returns.

A plugin that reads its own data on the other clients, the usual case, leaves the name out. One character's value goes
into a buffer of the caller's:

```cpp
hs::mesh::Subscribe("me/"); // once, in InitializePlugin

char target[96];
if (auto v = hs::mesh::Latest("toon01", "me/target", target); v && v->age_ms < 3000) { /* v->data: a view of target */ }
```

`Copy` takes a struct as well. The host never looks inside a value, so two plugins that share a header can send one:

```cpp
struct TargetInfo { // in the shared header
    uint32_t id;
    uint32_t hp_percent;
};

static bool WriteTarget(hs::mesh::Buffer& out) {
    const auto me = hs::GetPlayer();
    if (!me) return false;
    TargetInfo info{}; // {}: no stray bytes, which would make the same value look like a new one
    info.id = me->target_id;
    if (const auto target = hs::GetSpawn(info.id)) info.hp_percent = target->hp_percent;
    out.Copy(&info, sizeof info);
    return true;
}

static void OnTarget(const hs::mesh::Message& m) {
    TargetInfo info;
    if (m.data.size() != sizeof info) return; // another version of the plugin
    std::memcpy(&info, m.data.data(), sizeof info);
    WriteChatf("%s: target %u at %u%%", m.character.data(), info.id, info.hp_percent);
}
```

## Asking

### How it goes

1. `Ask` names a character, a question, the data to send and a timeout. It returns an id at once; the game never waits.
2. The plugin of the same name on that character's client (or the one named) has registered the question with `Handle`.
   Its function runs on that client's next frame.
3. It answers with `Answer` or `Refuse`, there and then or on a later frame: after a cast, say.
4. The asker's function runs on a later frame, once.

`AskAll` asks every client on this server, this one included. The function runs once for each result and then once more
with `Finished`. Clients without that plugin or question are left out, not reported.

### Results

Every question ends in exactly one of these, unless the asker cancels it or unloads:

| Result | Meaning |
|---|---|
| `Answered` | The data |
| `Refused` | The other plugin said no, with its reason, or unloaded before answering |
| `NotFound` | Nobody on this server plays that character here, or that plugin or question is not there |
| `Closed` | The client went away before answering |
| `TimedOut` | No answer in the time given |

- **The timeout** is checked each frame against the asker's own clock. An answer that comes after it is thrown away.
- **Nothing is asked twice.** The host does not repeat a question, since that could do a thing twice. A question to a
  client that is only just starting may be lost, and ends in `TimedOut`.

### C++ example

```cpp
// The side that answers.
hs::mesh::Handle("inventory", [](const hs::mesh::Question& q) {
    if (q.data == "Food") hs::mesh::Answer(q.id, "Misty Thicket Picnic x20");
    else hs::mesh::Refuse(q.id, "only Food is known");
});

// The side that asks: my own plugin on toon01, for at most two seconds.
hs::mesh::Ask("toon01", "inventory", "Food", 2000, [](const hs::mesh::Result& r) {
    switch (r.kind) {
    case hs::mesh::Answered: WriteChatf("%s has %s", r.character.data(), r.data.data()); break;
    case hs::mesh::TimedOut: WriteChatf("%s did not answer in time", r.character.data()); break;
    default: WriteChatf("%s: %s", r.character.data(), r.reason.data()); // refused, not found or closed
    }
});

// Another plugin's question: its name goes last.
hs::mesh::Ask("toon01", "inventory", "Food", 2000, OnFood, "boxstatus");
```

## The interface

### C, in `hailstone_plugin.h`

A versioned service, `get_service(host, "mesh", 1)`, so the ABI number stays and an older client answers NULL. C has no
optional arguments: `plugin` is an ordinary one, and NULL means the caller's own.

```c
#define HAILSTONE_SERVICE_MESH "mesh"

enum HS_MeshResults {
    HS_MESH_ANSWERED = 0,
    HS_MESH_REFUSED = 1,
    HS_MESH_NOT_FOUND = 2,
    HS_MESH_CLOSED = 3,
    HS_MESH_TIMED_OUT = 4,
    HS_MESH_FINISHED = 5 /* ask_all: no more answers come */
};

/* What a callback is given. Its pointers are good until the callback returns. Text ends in NUL; data does too, past
 * data_size. A field that does not apply is 0 or "". */
typedef struct HailstoneMeshMessage {
    uint32_t size;         /* of this struct */
    uint32_t result;       /* an answer: HS_MeshResults */
    uint64_t id;           /* a question's or an answer's */
    const char* plugin;    /* who sent it */
    const char* character;
    const char* name;      /* the topic or question */
    const char* reason;    /* an answer that is none: why */
    const void* data;
    uint32_t data_size;
    uint32_t age_ms;       /* a kept value's: since its plugin last gave it */
    uint64_t version;      /* a kept value's: new when it changes, never 0 */
} HailstoneMeshMessage;
typedef void (*HailstoneMeshFn)(void* user, const HailstoneMeshMessage* m);

/* The host's buffer for a provided value. Write at data + size and add to size. When capacity - size is too little,
 * grow(b, more) makes room for more bytes past size: what is written stays, and data may have moved. 1, or 0 past
 * 16 MB, when nothing changed. Good until the function it was given to returns. */
typedef struct HailstoneMeshBuffer {
    void* data;
    uint32_t size; /* 0 at the start */
    uint32_t capacity;
    int (*grow)(struct HailstoneMeshBuffer* b, uint32_t more);
} HailstoneMeshBuffer;

/* For plugins in C: adds bytes, growing the buffer when it must. 1, or 0 when there is no room. */
static inline int HailstoneMeshCopy(HailstoneMeshBuffer* b, const void* bytes, uint32_t count) {
    if (b->capacity - b->size < count && !b->grow(b, count)) return 0;
    memcpy((char*)b->data + b->size, bytes, count);
    b->size += count;
    return 1;
}

/* Writes a provided value into out. 1: send it. 0: no value now. */
typedef int (*HailstoneMeshFillFn)(void* user, HailstoneMeshBuffer* out);

typedef struct HailstoneMeshV1 {
    uint32_t size;
    /* Sharing. 1 done, 0 refused (a bad name, too large, a limit; for update and publish, no character in the
     * world). provide: state, fill called each interval_ms. update: fill called and the value sent now. */
    int (*provide)(void* host, const char* topic, uint32_t interval_ms, HailstoneMeshFillFn fill, void* user);
    int (*update)(void* host, const char* topic);
    int (*publish)(void* host, const char* topic, const void* data, uint32_t data_size); /* an event, sent once */
    int (*withdraw)(void* host, const char* topic); /* the value goes, and a provided one is no longer asked for */
    /* A token above 0, or 0. fn NULL: only keep latest() up to date. */
    uint64_t (*subscribe)(void* host, const char* plugin, const char* topic, HailstoneMeshFn fn, void* user);
    int (*unsubscribe)(void* host, uint64_t token);
    /* The value's full size, what fits written to out; -1 when there is none. */
    int (*latest)(void* host, const char* plugin, const char* character, const char* topic, void* out,
                  uint32_t out_size, uint32_t* age_ms, uint64_t* version);
    /* The same with no copy: fn is given the value where it lies, before this returns. 1, or 0 when there is none. */
    int (*view)(void* host, const char* plugin, const char* character, const char* topic, HailstoneMeshFn fn,
                void* user);
    /* fn for each character that has it, before this returns. How many. */
    int (*latest_all)(void* host, const char* plugin, const char* topic, HailstoneMeshFn fn, void* user);
    /* Asking. An id above 0, or 0 when refused (fn is then never called). */
    uint64_t (*ask)(void* host, const char* plugin, const char* character, const char* question, const void* data,
                    uint32_t data_size, uint32_t timeout_ms, HailstoneMeshFn fn, void* user);
    uint64_t (*ask_all)(void* host, const char* plugin, const char* question, const void* data, uint32_t data_size,
                        uint32_t timeout_ms, HailstoneMeshFn fn, void* user);
    int (*cancel)(void* host, uint64_t id);
    /* Answering. fn NULL: no longer. */
    int (*handle)(void* host, const char* question, HailstoneMeshFn fn, void* user);
    int (*answer)(void* host, uint64_t id, const void* data, uint32_t data_size);
    int (*refuse)(void* host, uint64_t id, const char* reason);
    /* fn for each character online on this server, this one included. How many. */
    int (*peers)(void* host, HailstoneMeshFn fn, void* user);
} HailstoneMeshV1;
```

### C++, in `hailstone_plugin.hpp`

`hs::mesh` has the same calls, with the plugin's name as an optional last argument.

- **`Buffer`** wraps C's `HailstoneMeshBuffer`. `Copy` and `Format` grow it when they must. A value that would pass 16
  MB is not sent, and the log names it.
- **Names and data** are `std::string_view`, in and out, so that the wrapper makes no strings. A plugin that wants to
  keep something past the function it was given to copies it.
- **`Latest`** takes the caller's array and gives a `std::optional` of a view of it, the age and the version. Given a
  function instead, it is C's `view`.
- **Functions** can be of any kind. One that is kept (`Provide`, `Subscribe`, `Handle`, `Ask`) is stored once, when it
  is given; `Latest`, `LatestAll` and `Peers` call theirs directly.
- **On a client without the service** each call does nothing and says so by its result; `hs::mesh::Available()` tells.

### Lua

`hailstone.service("mesh", 1)`, with the same calls. Values are strings, as bytes; a script that wants tables between
scripts has the actors. Functions run at the script's pulse and cannot `mq.delay`, as an actor's handler cannot.

```lua
local mq = require('mq')
local mesh = require('hailstone').service('mesh', 1)
if mesh then
    mesh.provide('me/level', 5000, function() return tostring(mq.TLO.Me.Level()) end)
    mesh.subscribe('me/', nil, 'boxstatus')
    local target, age = mesh.latest('toon01', 'me/target', 'boxstatus')
end
```

### Rules for every call

- **Thread.** The client's own, or a thread using `lend_thread`, as all host functions.
- **When functions run.** In the client's frame, before the plugins' pulse and beside the broadcast commands, never
  from inside the call that caused them. `update`, `view`, `latest_all` and `peers` are the exception: they call back
  before they return.
- **Order.** What one client sends arrives in the order sent. There is none between clients.
- **Permissions.** None is needed to use the mesh, as with actors. What a plugin does with a message is held to its own
  permissions.
- **Cleaning up.** When a plugin or script ends, its subscriptions, kept values, questions and handlers go with it.
- **Data is plain bytes.** A plugin documents its topics and their format; others will depend on them.

## How it is built

- **The mesh** (`net/actor_mesh`): the topics `p/...` and `q<uuid>`, and one more list of arrived messages beside those
  of the actors and the broadcast commands. Questions, answers and published data share that list, so they keep their
  order. Topic filters are set once today, at the start; they now come and go while it runs, so the network thread takes
  them from the main thread as it takes messages, and `platform::ZmqPubSub` gains `unsubscribe`. It also gains a way to
  receive that hands over each message in place, for "Allocations".
- **Messages** (`net/plugin_message.{h,cpp}`, new): the published message's bytes, with `core/byte_io.h`. The decoder
  joins the fuzz lists.
- **The plugins' side** (`plugin/plugin_mesh.{h,cpp}`, new): kept values sent and received, subscriptions, questions,
  limits. One object, which both the SDK's table and the Lua service call.
- **Questions** use a second `net::actors::Bus` over the same mesh. It already matches answers to questions and reports
  a missing recipient or a closed client. Each question is tagged as its own owner, so a timeout or a cancel is its
  `forget_calls`, and the bus needs no change. It matches a mailbox by the end of its name, so a question's mailbox
  starts with a character no name may have.
- **`app/automation`** owns it and runs it each frame just before the plugins' pulse.
- **Headless boxes** wait between passes until something wakes them. Events, questions and answers wake a box. Kept
  values do not, but for an `Update`: they wait for its next pass, at most 33 ms, or they would have it running without
  need.
- **A window that shows a box** runs no plugins, so it publishes nothing, answers nothing and drops what comes.

### Queues and the high-water mark

Several limits stand between two clients, and they are easy to confuse:

| | Limit | Full when |
|---|---|---|
| ZeroMQ's high-water mark, for each connection, at each end | 10,000 messages | The other client's network thread stops reading |
| Arrived, waiting for the frame: actors | 10,000 | The game's frame is stuck, as in a long load |
| The same: broadcast commands | 1,000 | The same |
| The same: plugins' events, questions and answers | 10,000 | The same |
| The same: kept values | None needed: one place for each value | Never |

**The mark stays at 10,000.** The network thread reads even while the game's frame is stuck, so a slow zone does not
fill ZeroMQ's queue. Only a client that is stopped altogether does, as in a debugger. The mark reserves nothing, so
50,000 or 100,000 would cost nothing in play, but would bring nothing either: a stopped client would come back to a
longer line of old messages, and each sender would hold more for it, some 13 MB and the messages' data at 100,000
against 1.3 MB.

**How long a stall each can take.** The mark is for one connection, not for all a client receives. With twenty clients
that each send ten values every 250 ms, all reading all of them:

| | Messages a second | 10,000 is |
|---|---|---|
| One connection: one sender to one reader | 40 | 250 seconds, and as much again at the other end |
| Into one client, from the nineteen others | 760 | 13 seconds |

The second row is why kept values do not wait in line for the frame: a zone load can take longer than 13 seconds, and
they would push out events. A kept value has one place, where a newer one takes over from the last, and only events,
questions and answers wait in line.

If the trial in step 4 drops anything, these are single constants to raise.

### Older clients

The presence file says whether a client takes plugin messages, as it does for broadcast commands. A client without the
line is not asked anything (`NotFound`) and is not in `peers`. It is sent nothing, since it subscribed to none of it.

### Switch

`hailstone.ini` `plugins.network`, `local` (the default) or `off`, read at start and shared by a box set's clients as
`broadcast.network` is. Off, plugins in the one client still reach each other. A build without ZeroMQ is the same.

### Starting limits

Meant to catch a runaway plugin, not to be met. Per plugin or script:

| | |
|---|---|
| Kept values | 1,000 |
| Subscriptions | 256 |
| Questions waiting for an answer | 1,000 |
| Timeout | 1 ms to 10 minutes; 0 means 5 seconds |
| Interval of a provided value | 10 ms or more; no upper limit |
| Events, questions and answers waiting for the next frame (all plugins) | 10,000, as the actors; past it the oldest go |

## Steps

1. **Sharing:** the mesh's topics and filters, `Provide`, `Update`, `Publish`, subscriptions, `Latest`, `LatestAll`,
   `Peers`, the C table and the C++ wrapper.
2. **Asking:** `Ask`, `AskAll`, `Handle`, `Answer`, `Refuse`, `Cancel`, timeouts.
3. **Lua:** the same calls as a service.
4. **Examples and a trial:** `BoxStatus` and `BoxWatch` as small plugins of their own, run with many clients.

Steps 1 to 3 go out in one release, so that the service's version 1 is whole.

## Tests

- **Unit:** the message's bytes (round trip, every cut and junk), names, exact and prefix subscriptions, limits.
- **Several meshes in one test,** as `tests/broadcast_test.cpp` does, with `tests/manual_clock.h`:
  - a provided value is asked for on its interval and no oftener;
  - one that outgrows its buffer comes whole, by `Copy`, by `Format` and by both in parts, with one call of the
    function;
  - a value goes out at its interval, whatever its size and whether or not it changed;
  - an `Update` sends at once, calls the function once, and starts the interval again;
  - its age climbs when the plugin stops giving it;
  - a version changes with the value and not when the same one comes again, and is new after the publisher restarts;
  - a frame stuck for a minute loses no event to the values that come meanwhile, and finds the newest of each value;
  - a client that starts late gets kept values and no old events;
  - values go when their plugin unloads, their character changes or their client closes;
  - each result of a question comes, and comes once; a late answer is dropped; a cancelled question is silent;
  - actors and broadcast commands never see plugin messages, nor the reverse;
  - a client without the service is left alone.
- **Allocations:** counted in a test, as `docs/dev-ui.md` asks of a hot window. After a warm-up, providing, sending,
  receiving and reading a thousand values makes none of ours, on either thread.
- **The SDK:** a test plugin using the table, as those in `tests/plugins`, and the same in Lua.
- **Trial, step 4:** twenty clients with ten kept values each. Measure frame time, messages a second and how long a
  question takes, and check that `/hsbc` is not slower for it.

Nothing here has been measured yet.

## Decided

- Hailstone's own mesh and its existing sockets; no socket of their own for plugins.
- Topics with kept values for state, and questions with answers, both in the first version.
- A plugin's own data by default; another plugin by name.
- On a value, one time and one number: `age_ms` for whether to trust it, `version` for whether to parse it again.
- Size and pace are the sender's. The mesh sends a value at the sender's interval, and has no rules of its own.
- State has one way in, `Provide`: asked for on an interval, written into the host's buffer, and sent at once on an
  `Update`. `Publish` is for events.
- Large messages are not split.
- E3Next stays on NetMQ.

## Open

- **Permissions.** As proposed, none. A plugin without `read` could then learn game state that another plugin with it
  publishes, as scripts can through actors. A permission would close that, but a server whose `hailstone.cfg` does not
  grant it would have the feature off.
- **Actors for compiled plugins.** An older item in todo.md asks for MacroQuest's `AddActor`, `SendToActor` and
  `ReplyToActor` in the SDK. Asking covers what they do between Hailstone's plugins. They would still help a plugin
  ported from MacroQuest, or one that talks to a Lua script's actors. Keep that item, or drop it?
- **Whether a publisher hears itself.** As proposed, its own client's subscriptions get what it publishes, as an actor's
  send to all does. A plugin that wants only the others compares the character's name.
