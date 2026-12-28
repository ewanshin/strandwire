// Comparison server for docs/benchmark.md, written the way Node.js usually writes a chat server: one
// event loop, a net server, a Set of sessions, and socket.write per frame. protobufjs loads
// ProtoLib/chat.proto at start. It speaks only what DummyClient needs (docs/specs/bench-servers.md).
//
// docs/benchmark.md의 비교 서버. Node.js가 채팅 서버를 흔히 쓰는 방식으로 쓴다: 이벤트 루프 하나,
// net 서버, 세션 Set, 프레임마다 socket.write. protobufjs가 시작할 때 ProtoLib/chat.proto를 읽는다.
// DummyClient에 필요한 것만 말한다(docs/specs/bench-servers.md).
'use strict';

const net = require('net');
const path = require('path');
const protobuf = require('protobufjs');

const TYPE_CONNECT = 1;
const TYPE_DATA = 3;
const TYPE_HEARTBEAT = 6;
const PING_REQ = 1;
const PING_RES = 2;
const NOOP_REQ = 3;
const NOOP_RES = 4;
const TUNNEL_LOBBY = 11;
// 0.0.11.1
const SERVER_SID = 0x0000_0000_000b_0001n;
const MAX_FRAME = 1 << 20;
// the limit NetworkServer (see tag v1.1.0) had when they were compared; counts frames not yet handed to the kernel
// 비교할 때 NetworkServer(v1.1.0 태그 참고)가 쓰던 한도. 아직 커널에 넘기지 않은 프레임을 센다
const MAX_SEND_QUEUE = 256;

function msgid(name) {
    let h = 2166136261;
    for (const b of Buffer.from(name, 'utf8')) {
        h ^= b;
        h = Math.imul(h, 16777619) >>> 0;
    }
    return h >>> 0;
}

const root = new protobuf.Root().loadSync(path.join(__dirname, '..', '..', 'ProtoLib', 'chat.proto'), {
    keepCase: true,
});
const LoginReq = root.lookupType('chat.login_req');
const LoginRes = root.lookupType('chat.login_res');
const ChatReq = root.lookupType('chat.chat_req');
const ChatRes = root.lookupType('chat.chat_res');
const ChatNoti = root.lookupType('chat.chat_noti');

const MSGID_LOGIN_REQ = msgid('chat.login_req');
const MSGID_LOGIN_RES = msgid('chat.login_res');
const MSGID_CHAT_REQ = msgid('chat.chat_req');
const MSGID_CHAT_RES = msgid('chat.chat_res');
const MSGID_CHAT_NOTI = msgid('chat.chat_noti');

function heartbeat(sub) {
    return Buffer.from([0, 0, 0, 2, TYPE_HEARTBEAT, sub]);
}

function connectAccept() {
    const out = Buffer.allocUnsafe(14);
    out.writeUInt32BE(10, 0);
    out[4] = TYPE_CONNECT;
    out[5] = TUNNEL_LOBBY;
    out.writeBigUInt64BE(SERVER_SID, 6);
    return out;
}

function data(id, type, fields) {
    const body = type.encode(fields).finish();
    const out = Buffer.allocUnsafe(18 + body.length);
    out.writeUInt32BE(14 + body.length, 0);
    out[4] = TYPE_DATA;
    out[5] = TUNNEL_LOBBY;
    out.writeBigUInt64BE(SERVER_SID, 6);
    out.writeUInt32BE(id, 14);
    out.set(body, 18);
    return out;
}

// Every session with the LOBBY tunnel open.
// LOBBY 터널을 연 모든 세션.
const room = new Set();
let nextPlayerId = 0;

class Session {
    constructor(socket) {
        this.socket = socket;
        this.pending = 0;
        this.closed = false;
        this.inRoom = false;
        this.name = '';
        this.playerId = 0;
        this.buf = Buffer.alloc(0);
        this.onWritten = () => {
            this.pending--;
        };
        socket.setNoDelay(true);
        socket.on('data', (chunk) => this.onData(chunk));
        socket.on('error', () => this.close());
        socket.on('close', () => this.close());
    }

    // A full queue closes the session.
    // 큐가 차면 세션을 닫는다.
    send(f) {
        if (this.closed) {
            return;
        }
        if (this.pending >= MAX_SEND_QUEUE) {
            this.close();
            return;
        }
        this.pending++;
        this.socket.write(f, this.onWritten);
    }

    close() {
        if (this.closed) {
            return;
        }
        this.closed = true;
        room.delete(this);
        this.socket.destroy();
    }

    onData(chunk) {
        this.buf = this.buf.length ? Buffer.concat([this.buf, chunk]) : chunk;
        let off = 0;
        while (!this.closed && this.buf.length - off >= 4) {
            const n = this.buf.readUInt32BE(off);
            if (n < 2 || n > MAX_FRAME) {
                this.close();
                return;
            }
            if (this.buf.length - off - 4 < n) {
                break;
            }
            const body = this.buf.subarray(off + 4, off + 4 + n);
            off += 4 + n;
            if (!this.handle(body)) {
                this.close();
                return;
            }
        }
        this.buf = this.buf.subarray(off);
    }

    // Returns false to close the connection.
    // 연결을 닫으려면 false를 반환한다.
    handle(body) {
        const type = body[0];
        const param = body[1];
        if (type === TYPE_HEARTBEAT) {
            if (param === NOOP_REQ) {
                this.send(heartbeat(NOOP_RES));
            } else if (param === PING_REQ) {
                this.send(heartbeat(PING_RES));
            }
            return true;
        }
        if (param !== TUNNEL_LOBBY || body.length < 10) {
            return true;
        }
        if (type === TYPE_CONNECT) {
            if (!this.inRoom) {
                this.inRoom = true;
                room.add(this);
            }
            this.send(connectAccept());
            return true;
        }
        // a DATA without msgid only refreshes liveness
        // msgid 없는 DATA는 생존 갱신일 뿐이다
        if (type !== TYPE_DATA || !this.inRoom || body.length < 14) {
            return true;
        }
        const id = body.readUInt32BE(10);
        const payload = body.subarray(14);
        try {
            if (id === MSGID_LOGIN_REQ) {
                const req = LoginReq.decode(payload);
                this.name = req.name;
                this.playerId = ++nextPlayerId;
                this.send(data(MSGID_LOGIN_RES, LoginRes, { error_code_: 0, player_id: this.playerId }));
            } else if (id === MSGID_CHAT_REQ) {
                const req = ChatReq.decode(payload);
                this.send(data(MSGID_CHAT_RES, ChatRes, { error_code_: 0 }));
                const noti = data(MSGID_CHAT_NOTI, ChatNoti, {
                    player_id: this.playerId,
                    name: this.name,
                    text: req.text,
                });
                for (const s of room) {
                    s.send(noti);
                }
            }
        } catch (e) {
            // parse failure or a missing required field
            // 파싱 실패 또는 필수 필드 누락
            return false;
        }
        return true;
    }
}

let ip = '127.0.0.1';
let port = 18765;
const args = process.argv.slice(2);
for (let i = 0; i + 1 < args.length; i += 2) {
    if (args[i] === '--ip') {
        ip = args[i + 1];
    } else if (args[i] === '--port') {
        port = Number(args[i + 1]);
    } else if (args[i] === '--threads') {
        // one event loop; accepted so that tools/bench.sh can pass it
        // 이벤트 루프는 하나다. tools/bench.sh가 넘길 수 있도록 받기만 한다
    } else {
        console.error('usage: node server.js [--ip 127.0.0.1] [--port 18765] [--threads 1]');
        process.exit(1);
    }
}

// tools/bench.sh stops the server with SIGINT
// tools/bench.sh는 SIGINT로 서버를 멈춘다
process.on('SIGINT', () => process.exit(0));
process.on('SIGTERM', () => process.exit(0));

net.createServer((socket) => new Session(socket)).listen(port, ip);
