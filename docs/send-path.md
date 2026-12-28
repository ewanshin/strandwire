# Send path: how the bottlenecks were removed

English | [한국어](send-path.ko.md)

How the way chat broadcasts are sent was changed, step by step. Each step gives the old behaviour, the new
behaviour, why it helps and, where one was recorded, the result.

- Steps 1 to 7 were done in the single server, `NetworkServer`. Its code is at the tag `v1.1.0`. Step 8 is today's
  structure.
- Numbers are Linux (WSL2), 1000 sessions, unless stated otherwise.
- Compare the numbers only between steps. They were measured with the earlier `DummyClient`, so they cannot be
  compared with the first table of `docs/benchmark.md`.

## What is expensive

- One chat line goes to 1000 recipients. Whatever one recipient costs is paid 1000 times.
- Sending one message to one recipient costs three things:

| Cost | Meaning |
|---|---|
| Kernel call | Every socket write crosses from user space into the kernel |
| Thread wakeup | Handing work to another thread means waking a sleeping thread |
| Task setup | A task that does the writing is created each time |

- Every step turns one of these from once per message into once per many messages.

## 0. Starting point

- Several worker threads share one work queue. Any thread handles any session.
- Every recipient has a send queue. A message entering it creates a write task, which writes one message at a
  time.
- "Write finished" goes to the shared work queue, and some thread wakes up to write the next message.

```mermaid
sequenceDiagram
    participant A as sender's thread
    participant R as recipients (1000)
    participant B as another thread
    participant K as kernel

    A->>A: lock and copy the session list
    loop every recipient
        A->>R: hand over the message
        R->>R: push to the send queue, create a write task
    end
    loop every message
        R->>K: write 1 message (kernel call)
        K-->>B: write finished (thread wakeup)
        B->>R: next message
    end
```

- Every message pays all three costs. 71% of CPU was in the kernel.

## 1. Write several messages at once

- Before: 40 messages waiting in a send queue are written 40 times. Kernel calls were 48% of server CPU.
- After: up to 64 waiting messages go out in one kernel call. The client receives the same bytes.
- Why: crossing into the kernel costs by the number of calls, not by the amount written.

```mermaid
sequenceDiagram
    participant R as recipient
    participant K as kernel

    rect rgba(128, 128, 128, 0.12)
    Note over R,K: before
    R->>K: message 1
    R->>K: message 2
    R->>K: … message 40
    end
    rect rgba(128, 128, 128, 0.12)
    Note over R,K: after
    R->>K: messages 1-40 at once
    end
```

- Result (8 threads, 1M msg/s offered): delivered 466,720 (only 653 sessions kept) → 962,870 (all 1000 kept).

## 2. One write task per session

- Before: with batching the send queue empties quickly. When it fills again a new write task is created. That
  setup was 21% of CPU.
- After: one write task is created with the session and lives as long as it. It sleeps on an empty queue and is
  woken when a message arrives.
- Why: creating and destroying goes away; only the wakeup remains.

```mermaid
sequenceDiagram
    participant S as whoever queues a message
    participant W as write task
    participant K as kernel

    rect rgba(128, 128, 128, 0.12)
    Note over S,K: before
    S->>W: create one if the queue was empty
    W->>K: write
    W->>W: gone when the queue empties
    end
    rect rgba(128, 128, 128, 0.12)
    Note over S,K: after
    Note over W: sleeps while the queue is empty
    S->>W: wake (thread wakeup)
    W->>K: write
    end
```

## 3. Continue in place after a write that finished at once

- Before: with room in the socket buffer a write finishes immediately. Still, "finished" goes to the shared work
  queue and wakes another thread. That was about a third of the thread wakeups.
- After: when a write finished immediately, no notice is sent; the same thread goes straight on to the next
  write.
- Why: nobody needs to be woken to hear about work that is already done.
- Exception: Windows always reports a finished write later, so this step has no effect there.

```mermaid
sequenceDiagram
    participant W as write task
    participant K as kernel
    participant B as another thread

    rect rgba(128, 128, 128, 0.12)
    Note over W,B: before
    W->>K: write (finishes at once)
    K-->>B: write finished, thread wakeup
    B->>W: continue
    end
    rect rgba(128, 128, 128, 0.12)
    Note over W,B: after
    W->>K: write (finishes at once)
    K-->>W: the same thread continues
    end
```

## 4. Failed experiment: write right away instead of waking

- Hypothesis: the wakeup of step 2 is a cost too (12% of CPU). If whoever queues a message writes it directly
  instead of waking the write task, it is faster.
- Change: the lifetime write task is removed; whoever queues a message writes it on the spot.
- What happened: the sender's thread wrote to all 1000 recipients itself, one after another. Each recipient's
  queue held only the message just added, so there was nothing to batch. The other threads sat idle.

```mermaid
sequenceDiagram
    participant A as sender's thread
    participant R as recipient
    participant K as kernel

    rect rgba(128, 128, 128, 0.12)
    Note over A,K: before: wake, write later
    A->>R: queue and wake (1000 recipients)
    Note over R: more messages pile up until it wakes
    R->>K: everything queued at once (on another thread)
    end
    rect rgba(128, 128, 128, 0.12)
    Note over A,K: experiment: queue and write at once
    loop 1000 recipients
        A->>K: write 1 message (all on one thread)
    end
    end
```

- Result: 1 thread at 1M msg/s went from 961k to 446k delivered, median latency from 9 ms to 2 s. The limit with 8
  threads went from about 5M to about 2.1M msg/s. Reverted.
- Lesson: the wakeup was not only a cost. It **deferred** the write, which gave messages time to pile up (step
  1's batching), and it spread the work over threads. Keep the deferral, but defer without waking a thread.

## 5. Every thread owns its sessions (shards)

- Before: every thread handles every session. So each recipient needs "who handles this session now" settled,
  and every handover wakes another thread. One chat line becomes 1000 handovers between threads.
- After:
  - A session lives for life on the thread it was first given. A thread with its sessions is a shard.
  - A broadcast is handed over once per shard, not once per recipient. The shard queues it on its own sessions.
  - Queuing does not write. The shard schedules one "write" at the end of its own to-do list.
  - Other broadcasts that arrive meanwhile pile up in the same queues. When the scheduled write runs, each session
    writes everything at once.
  - The session-list lock goes away.
- Why: this is step 4's lesson. Deferring to the end of its own to-do list wakes nobody, and while it defers
  messages pile up and batch.

```mermaid
sequenceDiagram
    participant S0 as shard 0 (sender)
    participant S1 as shard 1 to-do list
    participant R as shard 1 sessions
    participant K as kernel

    S0->>S1: hand over the chat (once per shard)
    S1->>R: first chat, only queued on each session
    S1->>S1: schedule "write" at the end (wakes nobody)
    S1->>R: later chats that arrived meanwhile pile up too
    S1->>R: the scheduled write runs
    loop every session
        R->>K: everything queued at once
    end
```

- Result (against step 3):

| Item | Before | After |
|---|---|---|
| Load 1 thread carries with every session kept | about 2M msg/s | 4M msg/s |
| Limit with 8 threads | about 5M msg/s | 6M msg/s |
| Thread switches (8 threads, 1M) | about 90k/s | about 6,700/s |
| Remaining CPU (8 threads, 1M) | - | 77% in the kernel's write |

- The higher the load, the more piles up before the scheduled write. Messages per write: 2.2 at 1M, 12.8 at 4M.
  So one thread's CPU falls as the load rises (98% at 2M, 88% at 4M).
- Cost: an idle thread cannot take work from a busy one. One slow piece of work delays every session on its shard.

## 6. When the kernel is short of memory, wait and write again

- Before: under heavy load on macOS the kernel refused writes with "no socket memory", and the server closed the
  session.
- After: no close. The part already sent is dropped and the rest is written again 10 ms later. Only after 1 s of
  refusals is the session closed.
- Why: the connection is not broken; the kernel is briefly busy. This is for stability, not speed.

```mermaid
sequenceDiagram
    participant R as session
    participant K as kernel

    rect rgba(128, 128, 128, 0.12)
    Note over R,K: before
    R->>K: write
    K-->>R: out of memory
    R->>R: close the connection
    end
    rect rgba(128, 128, 128, 0.12)
    Note over R,K: after
    R->>K: write
    K-->>R: out of memory (part may have gone out)
    R->>R: drop what was sent, wait 10 ms, new messages only queue
    R->>K: write the rest
    end
```

## 7. The deferral's side effect: a burst taken for a slow reader

- Before: a send queue over 256 messages meant "this client is not reading", so it was closed. But step 5
  defers the write. When 300 chat lines arrived at once, the queue passed 256 before the scheduled write ran,
  and a client that was reading fine was closed.
- After:
  1. A full queue with no write in progress only means the write has not run yet. Write right there before
     closing.
  2. The limit changes from 256 messages to 1 MiB. Memory is what the limit protects. On Windows a write keeps
     looking in progress (the exception in step 3), so the first change alone was not enough.
  3. A message count limit stays, raised to 4096. It keeps step 3's continued writes from nesting without end.
- Why: "the queue is full" alone cannot tell a burst from a slow reader. Give it the chance to write first, and
  look at size instead of count.

```mermaid
sequenceDiagram
    participant S as shard to-do list
    participant R as session
    participant K as kernel

    rect rgba(128, 128, 128, 0.12)
    Note over S,K: before
    loop 300 chat lines
        S->>R: queue
    end
    Note over R: 256 before the scheduled write, closed
    end
    rect rgba(128, 128, 128, 0.12)
    Note over S,K: after
    loop 300 chat lines
        S->>R: queue (small messages, far below 1 MiB)
    end
    S->>R: the scheduled write
    R->>K: 64 at a time
    end
```

- Result: the concurrent-chat test went from 24 of 50 failures on Linux and 9 of 50 on Windows to 0. Throughput
  unchanged.

## 8. Today: the same method in two processes

- Steps 1 to 7 were done in one server process, `NetworkServer`. Since `v2.0.0`, `GatewayServer` has the client
  connections and `ChatServer` the rooms.
- The code that writes to clients moved to the gateway. Steps 1, 3, 5, 6 and 7 are in use there unchanged.
- The same principles apply between the two processes:
  - `ChatServer` sends one chat line as one record with a recipient list, not once per recipient.
  - A record is not sent at once either. The send is scheduled at the end of the to-do list, and the records that
    piled up meanwhile go as one batch.
  - A gateway shard encodes a message once. The send queues of its recipients share that one buffer.

```mermaid
sequenceDiagram
    participant C as ChatServer shard
    participant L as gateway link thread
    participant S as gateway shard
    participant R as sessions of the shard
    participant K as kernel

    C->>C: one record per chat, schedule "send" at the end
    C->>L: the queued records as one batch
    L->>S: split by shard (once per shard)
    S->>R: encode once, only queued on each session
    S->>S: schedule "write" at the end
    S->>R: the scheduled write runs
    loop every session
        R->>K: everything queued at once
    end
```

- The measurements against the single server are in `docs/benchmark.md`, "Results: 1000 sessions in one room".

## Summary

| Cost | Starting point | Now |
|---|---|---|
| Kernel call | Once per message | Once per up to 64 |
| Task setup | Each time the queue ran empty | None |
| Write-finished notice | Wakes another thread | The same thread continues |
| Broadcast handover | Between threads per recipient | Once per shard |
| Session-list lock | Every chat | None |

## Where it is in the code

Today's code is in wirecore, `wirecore/gateway/`.

| Step | Commit | Code today |
|---|---|---|
| 1 | `e8ddfb7` | `gateway_session::start_write` |
| 2 | `3389100` | None. Step 5 removed it |
| 3 | `f66c669` | `gateway_session::write_views` |
| 4 | `f5d9dea`, `ae1ebee` | - |
| 5 | `bd6f178` | `gateway_shard::want_flush`, `gateway_shard::flush` |
| 6 | `7b68ed5` | `gateway_session::retry_write` |
| 7 | `1ac0632` | `gateway_session::send` |
