# Chat protocol

English | [한국어](protocol.ko.md)

The messages the chat clients and `ChatServer` exchange: fields, replies, error codes, the flow, and byte examples.

- The messages travel in LPN frames on the LOBBY tunnel. The frames, tunnels, sids, heartbeats and the msgid hash are
  wirecore's and are specified in [wirecore's `docs/protocol.md`](https://github.com/ewanshin/wirecore/blob/master/docs/protocol.md).
- The section numbers are the same in both documents, so this one starts at 8.
- Messages: `ProtoLib/chat.proto`. Error codes: `ProtoLib/error_code.proto`.
- `test_documented_examples` in `tests/wire_test.cpp` checks the msgids of section 8 and the examples of section 11.

| Topic | Section of wirecore's document |
|---|---|
| Framing, limits, timeouts | 1-3 |
| Packet types, heartbeats, tunnel ids | 4 |
| Opening and closing a tunnel, sid | 5, 6 |
| msgid | 7 |
| Design decisions and changing the wire | 13-16 |
| The link between `GatewayServer` and `ChatServer` | 17 |

## 8. LOBBY tunnel messages

`ProtoLib/chat.proto`, package `chat`.

| Message | msgid (decimal) | msgid (hex) | Direction |
|---|---|---|---|
| `chat.login_req` | 2267621343 | 87 29 27 DF | client → server |
| `chat.login_res` | 2301176581 | 89 29 2B 05 | server → client |
| `chat.chat_req` | 1118036162 | 42 A3 E0 C2 | client → server |
| `chat.chat_res` | 1084480924 | 40 A3 DD 9C | server → client |
| `chat.chat_noti` | 2575960202 | 99 8A 08 8A | server → room members |
| `chat.join_room_req` | 939004844 | 37 F8 13 AC | client → server |
| `chat.join_room_res` | 972560082 | 39 F8 16 D2 | server → client |
| `chat.leave_room_req` | 2835538883 | A9 02 E3 C3 | client → server |
| `chat.leave_room_res` | 2869094121 | AB 02 E6 E9 | server → client |
| `chat.room_member_noti` | 1775779620 | 69 D8 3F 24 | server → room members |
| `chat.room_list_req` | 2901882082 | AC F7 34 E2 | client → server |
| `chat.room_list_res` | 2868326844 | AA F7 31 BC | server → client |

Fields:

| Message | No. | Field | Type | Rule |
|---|---|---|---|---|
| `login_req` | 1 | `name` | `string` | required. 1-64 bytes, UTF-8 |
| `login_res` | 1 | `error_code_` | `int32` | required |
| | 2 | `player_id` | `int32` | optional. Only on success. Starts at 1 and increases |
| `chat_req` | 1 | `text` | `string` | required. UTF-8 |
| `chat_res` | 1 | `error_code_` | `int32` | required |
| `chat_noti` | 1 | `player_id` | `int32` | required. The sender |
| | 2 | `name` | `string` | required. Filled by the server; cannot be forged |
| | 3 | `text` | `string` | required |
| `join_room_req` | 1 | `room_id` | `int32` | required. 1 or more |
| `join_room_res` | 1 | `error_code_` | `int32` | required |
| | 2 | `room_id` | `int32` | optional. Only on success |
| | 3 | `member_count` | `int32` | optional. Only on success. Includes the joiner |
| `leave_room_req` | - | - | - | No fields |
| `leave_room_res` | 1 | `error_code_` | `int32` | required |
| `room_member_noti` | 1 | `player_id` | `int32` | required. The member who joined or left |
| | 2 | `name` | `string` | required |
| | 3 | `joined` | `bool` | required. `true` = joined, `false` = left |
| `room_list_req` | - | - | - | No fields |
| `room_list_res` | 1 | `error_code_` | `int32` | required |
| | 2 | `rooms` | `room_info` | repeated. Rooms with members, in `room_id` order |
| | 3 | `max_members` | `int32` | optional. Only on success. The size limit of one room (`room.max_members`) |
| `room_info` | 1 | `room_id` | `int32` | required |
| | 2 | `member_count` | `int32` | required. Members who have joined, at least 1 |

Server handling:

| Request | Condition | Reply |
|---|---|---|
| `login_req` | Already logged in | `login_res{ALREADY_LOGGED_IN}` |
| | Name empty, over 64 bytes, or not UTF-8 | `login_res{INVALID_NAME}` |
| | Otherwise | `login_res{SUCCESS, player_id}` |
| `chat_req` | Before login | `chat_res{NOT_LOGGED_IN}` |
| | Not in a room, or `join_room_res` not received yet | `chat_res{NOT_IN_ROOM}` |
| | Not UTF-8 | `chat_res{INVALID_TEXT}`. Nothing is sent to the room |
| | Otherwise | `chat_res{SUCCESS}`, then `chat_noti` to the room |
| `join_room_req` | Before login | `join_room_res{NOT_LOGGED_IN}` |
| | `room_id` < 1 | `join_room_res{INVALID_ROOM}` |
| | In a room, or a join not answered yet | `join_room_res{ALREADY_IN_ROOM}` |
| | The room has `room.max_members` members (default 300) | `join_room_res{ROOM_FULL}` |
| | Otherwise | `join_room_res{SUCCESS, room_id, member_count}`. `room_member_noti{joined=true}` to the other members |
| `leave_room_req` | Before login | `leave_room_res{NOT_LOGGED_IN}` |
| | Not in a room | `leave_room_res{NOT_IN_ROOM}` |
| | Otherwise | `leave_room_res{SUCCESS}`. `room_member_noti{joined=false}` to the remaining members |
| `room_list_req` | Before login | `room_list_res{NOT_LOGGED_IN}` |
| | Otherwise (in a room or not) | `room_list_res{SUCCESS, rooms, max_members}` |

Rooms:

- A room exists while it has members. The first join creates it; the last member out removes it.
- A session is in at most one room. To change rooms, leave first.
- `chat_noti` goes to every member of the sender's room, including the sender. The sender receives `chat_res` first, then `chat_noti`.
- Every member sees the room's `chat_noti` and `room_member_noti` in the same order.
- No packet of a room arrives before `join_room_res` or after `leave_room_res`. So `chat_noti` carries no room id.
- Three ways out: `leave_room_req`, DISCONNECT of the LOBBY tunnel, closing the connection. Each sends `room_member_noti{joined=false}` to the other members.
- A login survives closing and reopening the LOBBY tunnel on the same connection within `linger_ms` (default 30 seconds). The session comes back in no room.
- `room_member_noti` does not go to the member it names. There is no member list; `join_room_res` gives only the count.
- `room_list_res` is a snapshot gathered from every shard; counts may have changed by the time it arrives.
- The list is not paged: a room takes at most 12 bytes, so 65,000 rooms fit in a 1 MiB frame.

Message-level errors:

| Situation | Server action |
|---|---|
| Unknown msgid | Log and ignore |
| Missing required field | Log and ignore |
| Payload of 1-3 bytes (shorter than a msgid) | Close the connection |
| protobuf parse failure | Close the connection |

`.proto` conventions:

- `syntax = "proto2"`. The package name is part of the msgid, so package and message names are wire contracts.
- Message names are lower snake_case with suffix `_req` / `_res` / `_noti`.
- The first field of every response is `required int32 error_code_ = 1;`.
- `req` and `res` are paired by name only. There is no correlation id in the header. Two concurrent requests of the same kind cannot be told apart.

## 9. Error codes

`ProtoLib/error_code.proto`, package `nserror`. Carried in the first field `error_code_` of every `_res`.

| Value | Name | Meaning |
|---|---|---|
| 0 | `SUCCESS` | Success |
| 1 | `SYSTEM_ERROR` | System error |
| 200 | `NOT_LOGGED_IN` | Request before login |
| 201 | `ALREADY_LOGGED_IN` | This session is already logged in |
| 202 | `INVALID_NAME` | Name empty, too long, or not UTF-8 |
| 203 | `INVALID_TEXT` | Chat text not UTF-8 |
| 204 | `ROOM_FULL` | The room has `room.max_members` members |
| 205 | `INVALID_ROOM` | `room_id` < 1 |
| 206 | `ALREADY_IN_ROOM` | In a room or joining one; leave first |
| 207 | `NOT_IN_ROOM` | `chat_req` or `leave_room_req` outside a room |

Ranges (100 per domain): 1-99 system, 100-199 auth, 200-299 lobby, 300-399 item, 400-499 quest, 500-599 region.

## 10. Flow

```
client                        GatewayServer + ChatServer
    |--- TCP connect -------------------------->|
    |--- CONNECT  tunnel=11 sid=0.0.11.0 ------>|   open the LOBBY tunnel (anycast)
    |<-- CONNECT  tunnel=11 sid=0.0.11.1 -------|   accepted; use this sid in later DATA
    |--- DATA chat.login_req{name} ------------>|
    |<-- DATA chat.login_res{0, player_id} -----|
    |--- DATA chat.room_list_req{} ------------>|
    |<-- DATA chat.room_list_res{0, rooms} -----|   (room_id, member_count) in room_id order
    |--- DATA chat.join_room_req{room_id} ----->|
    |<-- DATA chat.join_room_res{0, id, n} -----|   n members, the client included
                                                    room_member_noti{joined=true} to the others
    |--- DATA chat.chat_req{text} ------------->|
    |<-- DATA chat.chat_res{0} -----------------|
    |<-- DATA chat.chat_noti{id, name, text} ---|   also to every other member of the room
    |--- DATA chat.leave_room_req{} ----------->|
    |<-- DATA chat.leave_room_res{0} -----------|   room_member_noti{joined=false} to the others
    |--- HEARTBEAT NOOPREQ -------------------->|   every 3 seconds
    |<-- HEARTBEAT NOOPRES ---------------------|
```

Failure cases:

| Client behaviour | Server response |
|---|---|
| DATA without opening the tunnel | The gateway opens the tunnel first, as for CONNECT |
| CONNECT to a tunnel no backend serves (e.g. REGION), or while `ChatServer` is not up | FAILED. Connection stays up |
| `ChatServer` stops while the tunnel is open | DISCONNECT. Connection stays up |
| `frame_len` < 2 or > 1 MiB | Connection closed |
| Tunnel packet too short to hold the 8-byte `server_sid` | Connection closed |
| Tunnel packet with tunnel id (`param_`) ≥ 32 | Connection closed |
| Nothing sent for 5 seconds | Connection closed |

## 11. Byte examples

Server sid is `0.0.11.1`. `|` is a visual separator, not data.

CONNECT request (anycast), 14 bytes:
```
00 00 00 0A | 01 | 0B | 00 00 00 00 00 0B 00 00
```

CONNECT accept, 14 bytes:
```
00 00 00 0A | 01 | 0B | 00 00 00 00 00 0B 00 01
```

`chat.login_req{name="alice"}`, 25 bytes:
```
00 00 00 15 | 03 | 0B | 00 00 00 00 00 0B 00 01 | 87 29 27 DF | 0A 05 61 6C 69 63 65
```

`chat.login_res{error_code_=0, player_id=1}`, 22 bytes:
```
00 00 00 12 | 03 | 0B | 00 00 00 00 00 0B 00 01 | 89 29 2B 05 | 08 00 10 01
```

`chat.chat_req{text="hi"}`, 22 bytes:
```
00 00 00 12 | 03 | 0B | 00 00 00 00 00 0B 00 01 | 42 A3 E0 C2 | 0A 02 68 69
```

`chat.chat_res{error_code_=0}`, 20 bytes:
```
00 00 00 10 | 03 | 0B | 00 00 00 00 00 0B 00 01 | 40 A3 DD 9C | 08 00
```

`chat.chat_noti{player_id=1, name="alice", text="hi"}`, 31 bytes:
```
00 00 00 1B | 03 | 0B | 00 00 00 00 00 0B 00 01 | 99 8A 08 8A | 08 01 12 05 61 6C 69 63 65 1A 02 68 69
```

`chat.join_room_req{room_id=7}`, 20 bytes:
```
00 00 00 10 | 03 | 0B | 00 00 00 00 00 0B 00 01 | 37 F8 13 AC | 08 07
```

`chat.join_room_res{error_code_=0, room_id=7, member_count=12}`, 24 bytes:
```
00 00 00 14 | 03 | 0B | 00 00 00 00 00 0B 00 01 | 39 F8 16 D2 | 08 00 10 07 18 0C
```

`chat.leave_room_req{}`, 18 bytes:
```
00 00 00 0E | 03 | 0B | 00 00 00 00 00 0B 00 01 | A9 02 E3 C3
```

`chat.room_member_noti{player_id=1, name="alice", joined=true}`, 29 bytes:
```
00 00 00 19 | 03 | 0B | 00 00 00 00 00 0B 00 01 | 69 D8 3F 24 | 08 01 12 05 61 6C 69 63 65 18 01
```

`chat.room_list_req{}`, 18 bytes:
```
00 00 00 0E | 03 | 0B | 00 00 00 00 00 0B 00 01 | AC F7 34 E2
```

`chat.room_list_res{error_code_=0, rooms=[{room_id=7, member_count=2}, {room_id=8, member_count=1}], max_members=300}`, 35 bytes:
```
00 00 00 1F | 03 | 0B | 00 00 00 00 00 0B 00 01 | AA F7 31 BC | 08 00 12 04 08 07 10 02 12 04 08 08 10 01 18 AC 02
```

## 12. Writing a client in another language

Follow the list in section 12 of wirecore's document. For the chat messages:

- Use the `.proto` files in `ProtoLib/` as they are.
- Send `join_room_req` before chatting. A `chat_req` outside a room gets `NOT_IN_ROOM`.
- Compare the output byte by byte with the examples in section 11.

## Adding a message

1. Define it in `ProtoLib/chat.proto`, by the conventions of section 8. The msgid comes from the name.
2. Follow "Change procedures" in `docs/architecture.md` for the handler and the clients.
3. Add its fields, replies and msgid to section 8, and an example to section 11.
4. Add both to `test_documented_examples`.

Renaming a message or its package changes its msgid, so every client must change with it.
