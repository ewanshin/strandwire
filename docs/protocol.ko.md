# 채팅 프로토콜

[English](protocol.md) | 한국어

채팅 클라이언트와 `ChatServer`가 주고받는 메시지: 필드, 답, 오류 코드, 흐름, 바이트 예제.

- 메시지는 LOBBY 터널의 LPN 프레임에 실린다. 프레임, 터널, sid, 하트비트, msgid 해시는 wirecore의 것이고
  [wirecore의 `docs/protocol.ko.md`](https://github.com/ewanshin/wirecore/blob/master/docs/protocol.ko.md)에 정의되어 있다.
- 두 문서의 절 번호는 같다. 그래서 이 문서는 8절부터 시작한다.
- 메시지: `ProtoLib/chat.proto`. 오류 코드: `ProtoLib/error_code.proto`.
- `tests/wire_test.cpp`의 `test_documented_examples`가 8절의 msgid와 11절의 예제를 확인한다.

| 주제 | wirecore 문서의 절 |
|---|---|
| 프레이밍, 한도, 타임아웃 | 1-3 |
| 패킷 타입, 하트비트, 터널 id | 4 |
| 터널 열기와 닫기, sid | 5, 6 |
| msgid | 7 |
| 설계 결정과 와이어 변경 | 13-16 |
| `GatewayServer`와 `ChatServer` 사이의 link | 17 |

## 8. LOBBY 터널 메시지

`ProtoLib/chat.proto`, 패키지 `chat`.

| 메시지 | msgid (10진) | msgid (16진) | 방향 |
|---|---|---|---|
| `chat.login_req` | 2267621343 | 87 29 27 DF | 클라이언트 → 서버 |
| `chat.login_res` | 2301176581 | 89 29 2B 05 | 서버 → 클라이언트 |
| `chat.chat_req` | 1118036162 | 42 A3 E0 C2 | 클라이언트 → 서버 |
| `chat.chat_res` | 1084480924 | 40 A3 DD 9C | 서버 → 클라이언트 |
| `chat.chat_noti` | 2575960202 | 99 8A 08 8A | 서버 → 방 멤버 |
| `chat.join_room_req` | 939004844 | 37 F8 13 AC | 클라이언트 → 서버 |
| `chat.join_room_res` | 972560082 | 39 F8 16 D2 | 서버 → 클라이언트 |
| `chat.leave_room_req` | 2835538883 | A9 02 E3 C3 | 클라이언트 → 서버 |
| `chat.leave_room_res` | 2869094121 | AB 02 E6 E9 | 서버 → 클라이언트 |
| `chat.room_member_noti` | 1775779620 | 69 D8 3F 24 | 서버 → 방 멤버 |
| `chat.room_list_req` | 2901882082 | AC F7 34 E2 | 클라이언트 → 서버 |
| `chat.room_list_res` | 2868326844 | AA F7 31 BC | 서버 → 클라이언트 |

필드:

| 메시지 | 번호 | 필드 | 타입 | 규칙 |
|---|---|---|---|---|
| `login_req` | 1 | `name` | `string` | required. 1-64바이트, UTF-8 |
| `login_res` | 1 | `error_code_` | `int32` | required |
| | 2 | `player_id` | `int32` | optional. 성공 시에만. 1부터 시작해 증가한다 |
| `chat_req` | 1 | `text` | `string` | required. UTF-8 |
| `chat_res` | 1 | `error_code_` | `int32` | required |
| `chat_noti` | 1 | `player_id` | `int32` | required. 보낸 사람 |
| | 2 | `name` | `string` | required. 서버가 채운다. 위조할 수 없다 |
| | 3 | `text` | `string` | required |
| `join_room_req` | 1 | `room_id` | `int32` | required. 1 이상 |
| `join_room_res` | 1 | `error_code_` | `int32` | required |
| | 2 | `room_id` | `int32` | optional. 성공 시에만 |
| | 3 | `member_count` | `int32` | optional. 성공 시에만. 들어온 사람을 포함한다 |
| `leave_room_req` | - | - | - | 필드 없음 |
| `leave_room_res` | 1 | `error_code_` | `int32` | required |
| `room_member_noti` | 1 | `player_id` | `int32` | required. 들어오거나 나간 멤버 |
| | 2 | `name` | `string` | required |
| | 3 | `joined` | `bool` | required. `true` = 입장, `false` = 퇴장 |
| `room_list_req` | - | - | - | 필드 없음 |
| `room_list_res` | 1 | `error_code_` | `int32` | required |
| | 2 | `rooms` | `room_info` | repeated. 멤버가 있는 방, `room_id` 오름차순 |
| | 3 | `max_members` | `int32` | optional. 성공 시에만. 방 하나의 정원(`room.max_members`) |
| `room_info` | 1 | `room_id` | `int32` | required |
| | 2 | `member_count` | `int32` | required. 입장한 멤버 수, 1 이상 |

서버 처리:

| 요청 | 조건 | 응답 |
|---|---|---|
| `login_req` | 이미 로그인됨 | `login_res{ALREADY_LOGGED_IN}` |
| | 이름이 비었거나, 64바이트를 넘거나, UTF-8이 아님 | `login_res{INVALID_NAME}` |
| | 그 외 | `login_res{SUCCESS, player_id}` |
| `chat_req` | 로그인 전 | `chat_res{NOT_LOGGED_IN}` |
| | 방에 없음, 또는 아직 `join_room_res`를 받지 않음 | `chat_res{NOT_IN_ROOM}` |
| | UTF-8이 아님 | `chat_res{INVALID_TEXT}`. 방에 아무것도 보내지 않는다 |
| | 그 외 | `chat_res{SUCCESS}` 다음 방에 `chat_noti` |
| `join_room_req` | 로그인 전 | `join_room_res{NOT_LOGGED_IN}` |
| | `room_id` < 1 | `join_room_res{INVALID_ROOM}` |
| | 방에 있음, 또는 입장에 아직 답이 없음 | `join_room_res{ALREADY_IN_ROOM}` |
| | 방 인원이 `room.max_members`(기본 300)명 | `join_room_res{ROOM_FULL}` |
| | 그 외 | `join_room_res{SUCCESS, room_id, member_count}`. 다른 멤버들에게 `room_member_noti{joined=true}` |
| `leave_room_req` | 로그인 전 | `leave_room_res{NOT_LOGGED_IN}` |
| | 방에 없음 | `leave_room_res{NOT_IN_ROOM}` |
| | 그 외 | `leave_room_res{SUCCESS}`. 남은 멤버들에게 `room_member_noti{joined=false}` |
| `room_list_req` | 로그인 전 | `room_list_res{NOT_LOGGED_IN}` |
| | 그 외(방 안이든 밖이든) | `room_list_res{SUCCESS, rooms, max_members}` |

방:

- 방은 멤버가 있는 동안 존재한다. 첫 입장이 방을 만들고, 마지막 멤버가 나가면 없어진다.
- 세션은 많아야 방 하나에 있다. 방을 바꾸려면 먼저 나간다.
- `chat_noti`는 보낸 사람의 방의 모든 멤버에게 간다. 보낸 사람도 포함한다. 보낸 사람은 `chat_res`를 먼저 받고 그다음 `chat_noti`를 받는다.
- 모든 멤버가 방의 `chat_noti`와 `room_member_noti`를 같은 순서로 본다.
- 방의 패킷은 `join_room_res` 전에도, `leave_room_res` 뒤에도 오지 않는다. 그래서 `chat_noti`에 방 id가 없다.
- 나가는 방법은 셋이다: `leave_room_req`, LOBBY 터널의 DISCONNECT, 연결 끊기. 어느 쪽이든 다른 멤버들에게 `room_member_noti{joined=false}`가 간다.
- 같은 연결에서 LOBBY 터널을 닫고 `linger_ms`(기본 30초) 안에 다시 열면 로그인이 남는다. 세션은 방 없이 돌아온다.
- `room_member_noti`는 그것이 가리키는 멤버에게는 가지 않는다. 멤버 목록은 없다. `join_room_res`는 인원 수만 준다.
- `room_list_res`는 모든 샤드에서 모은 순간 상태다. 도착할 때쯤 인원이 바뀌었을 수 있다.
- 목록은 페이지로 나누지 않는다: 방 하나가 최대 12바이트라서 방 65,000개도 1 MiB 프레임에 들어간다.

메시지 수준 오류:

| 상황 | 서버 동작 |
|---|---|
| 알 수 없는 msgid | 로그만 남기고 무시한다 |
| required 필드 누락 | 로그만 남기고 무시한다 |
| 페이로드가 1-3바이트 (msgid보다 짧음) | 연결을 닫는다 |
| protobuf 파싱 실패 | 연결을 닫는다 |

`.proto` 규약:

- `syntax = "proto2"`. 패키지 이름이 msgid의 일부이므로 패키지 이름과 메시지 이름은 와이어 계약이다.
- 메시지 이름은 소문자 snake_case에 접미사 `_req` / `_res` / `_noti`를 붙인다.
- 모든 응답의 첫 필드는 `required int32 error_code_ = 1;`이다.
- `req`와 `res`는 이름으로만 짝을 이룬다. 헤더에 상관 id는 없다. 같은 종류의 요청 둘이 동시에 있으면 구분할 수 없다.

## 9. 오류 코드

`ProtoLib/error_code.proto`, 패키지 `nserror`. 모든 `_res`의 첫 필드 `error_code_`에 실린다.

| 값 | 이름 | 의미 |
|---|---|---|
| 0 | `SUCCESS` | 성공 |
| 1 | `SYSTEM_ERROR` | 시스템 오류 |
| 200 | `NOT_LOGGED_IN` | 로그인 전 요청 |
| 201 | `ALREADY_LOGGED_IN` | 이 세션은 이미 로그인됨 |
| 202 | `INVALID_NAME` | 이름이 비었거나, 너무 길거나, UTF-8이 아님 |
| 203 | `INVALID_TEXT` | 채팅 텍스트가 UTF-8이 아님 |
| 204 | `ROOM_FULL` | 방 인원이 `room.max_members`명 |
| 205 | `INVALID_ROOM` | `room_id` < 1 |
| 206 | `ALREADY_IN_ROOM` | 방에 있거나 입장 중. 먼저 나가야 한다 |
| 207 | `NOT_IN_ROOM` | 방 밖에서 보낸 `chat_req`나 `leave_room_req` |

범위(도메인당 100): 1-99 시스템, 100-199 인증, 200-299 로비, 300-399 아이템, 400-499 퀘스트, 500-599 리전.

## 10. 흐름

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

실패 사례:

| 클라이언트 동작 | 서버 응답 |
|---|---|
| 터널을 열지 않고 DATA | gateway가 CONNECT처럼 터널을 먼저 연다 |
| 맡은 뒷단이 없는 터널(예: REGION)에 CONNECT, 또는 `ChatServer`가 떠 있지 않을 때의 CONNECT | FAILED. 연결은 유지된다 |
| 터널이 열린 동안 `ChatServer`가 멈춤 | DISCONNECT. 연결은 유지된다 |
| `frame_len` < 2 또는 > 1 MiB | 연결을 닫는다 |
| 8바이트 `server_sid`를 담기에 너무 짧은 터널 패킷 | 연결을 닫는다 |
| 터널 id(`param_`)가 32 이상인 터널 패킷 | 연결을 닫는다 |
| 5초 동안 아무것도 보내지 않음 | 연결을 닫는다 |

## 11. 바이트 예제

서버 sid는 `0.0.11.1`이다. `|`는 눈으로 구분하기 위한 표시이며 데이터가 아니다.

CONNECT 요청 (anycast), 14바이트:
```
00 00 00 0A | 01 | 0B | 00 00 00 00 00 0B 00 00
```

CONNECT 수락, 14바이트:
```
00 00 00 0A | 01 | 0B | 00 00 00 00 00 0B 00 01
```

`chat.login_req{name="alice"}`, 25바이트:
```
00 00 00 15 | 03 | 0B | 00 00 00 00 00 0B 00 01 | 87 29 27 DF | 0A 05 61 6C 69 63 65
```

`chat.login_res{error_code_=0, player_id=1}`, 22바이트:
```
00 00 00 12 | 03 | 0B | 00 00 00 00 00 0B 00 01 | 89 29 2B 05 | 08 00 10 01
```

`chat.chat_req{text="hi"}`, 22바이트:
```
00 00 00 12 | 03 | 0B | 00 00 00 00 00 0B 00 01 | 42 A3 E0 C2 | 0A 02 68 69
```

`chat.chat_res{error_code_=0}`, 20바이트:
```
00 00 00 10 | 03 | 0B | 00 00 00 00 00 0B 00 01 | 40 A3 DD 9C | 08 00
```

`chat.chat_noti{player_id=1, name="alice", text="hi"}`, 31바이트:
```
00 00 00 1B | 03 | 0B | 00 00 00 00 00 0B 00 01 | 99 8A 08 8A | 08 01 12 05 61 6C 69 63 65 1A 02 68 69
```

`chat.join_room_req{room_id=7}`, 20바이트:
```
00 00 00 10 | 03 | 0B | 00 00 00 00 00 0B 00 01 | 37 F8 13 AC | 08 07
```

`chat.join_room_res{error_code_=0, room_id=7, member_count=12}`, 24바이트:
```
00 00 00 14 | 03 | 0B | 00 00 00 00 00 0B 00 01 | 39 F8 16 D2 | 08 00 10 07 18 0C
```

`chat.leave_room_req{}`, 18바이트:
```
00 00 00 0E | 03 | 0B | 00 00 00 00 00 0B 00 01 | A9 02 E3 C3
```

`chat.room_member_noti{player_id=1, name="alice", joined=true}`, 29바이트:
```
00 00 00 19 | 03 | 0B | 00 00 00 00 00 0B 00 01 | 69 D8 3F 24 | 08 01 12 05 61 6C 69 63 65 18 01
```

`chat.room_list_req{}`, 18바이트:
```
00 00 00 0E | 03 | 0B | 00 00 00 00 00 0B 00 01 | AC F7 34 E2
```

`chat.room_list_res{error_code_=0, rooms=[{room_id=7, member_count=2}, {room_id=8, member_count=1}], max_members=300}`, 35바이트:
```
00 00 00 1F | 03 | 0B | 00 00 00 00 00 0B 00 01 | AA F7 31 BC | 08 00 12 04 08 07 10 02 12 04 08 08 10 01 18 AC 02
```

## 12. 다른 언어로 클라이언트 작성하기

wirecore 문서 12절의 목록을 따른다. 채팅 메시지에서는:

- `ProtoLib/`의 `.proto` 파일을 그대로 쓴다.
- 채팅하기 전에 `join_room_req`를 보낸다. 방 밖의 `chat_req`는 `NOT_IN_ROOM`을 받는다.
- 출력을 11절의 예제와 바이트 단위로 비교한다.

## 메시지 추가

1. `ProtoLib/chat.proto`에 8절의 규약대로 정의한다. msgid는 이름에서 나온다.
2. 핸들러와 클라이언트는 `docs/architecture.ko.md`의 "변경 절차"를 따른다.
3. 8절에 필드, 답, msgid를, 11절에 예제를 더한다.
4. 둘 다 `test_documented_examples`에 더한다.

메시지나 패키지의 이름을 바꾸면 msgid가 바뀐다. 그러면 모든 클라이언트가 함께 바뀌어야 한다.
