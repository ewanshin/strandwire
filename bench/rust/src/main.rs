// Comparison server for docs/benchmark.md, written the way tokio usually writes a chat server: a reader
// and a writer task per connection, a room under a mutex, and a bounded mpsc per session that the writer
// drains into a BufWriter. It speaks only what DummyClient needs (docs/specs/bench-servers.md).
//
// docs/benchmark.md의 비교 서버. tokio가 채팅 서버를 흔히 쓰는 방식으로 쓴다: 연결마다 읽기·쓰기 task,
// mutex 아래의 방, 세션마다 크기가 정해진 mpsc 하나. 쓰기 task가 mpsc를 BufWriter로 비운다.
// DummyClient에 필요한 것만 말한다(docs/specs/bench-servers.md).
use std::collections::HashMap;
use std::sync::atomic::{AtomicI32, AtomicU64, Ordering};
use std::sync::{Arc, Mutex};

use bytes::{BufMut, Bytes, BytesMut};
use prost::Message;
use tokio::io::{AsyncReadExt, AsyncWriteExt, BufReader, BufWriter};
use tokio::net::tcp::{OwnedReadHalf, OwnedWriteHalf};
use tokio::net::{TcpListener, TcpStream};
use tokio::sync::mpsc;
use tokio_util::sync::CancellationToken;

pub mod chat {
    include!(concat!(env!("OUT_DIR"), "/chat.rs"));
}

const TYPE_CONNECT: u8 = 1;
const TYPE_DATA: u8 = 3;
const TYPE_HEARTBEAT: u8 = 6;
const PING_REQ: u8 = 1;
const PING_RES: u8 = 2;
const NOOP_REQ: u8 = 3;
const NOOP_RES: u8 = 4;
const TUNNEL_LOBBY: u8 = 11;
// 0.0.11.1
const SERVER_SID: u64 = 0x0000_0000_000B_0001;
const MAX_FRAME: u32 = 1 << 20;
// the limit NetworkServer (see tag v1.1.0) had when they were compared
// 비교할 때 NetworkServer(v1.1.0 태그 참고)가 쓰던 한도
const MAX_SEND_QUEUE: usize = 256;

const fn fnv1a(s: &str) -> u32 {
    let b = s.as_bytes();
    let mut h: u32 = 2166136261;
    let mut i = 0;
    while i < b.len() {
        h ^= b[i] as u32;
        h = h.wrapping_mul(16777619);
        i += 1;
    }
    h
}

const MSGID_LOGIN_REQ: u32 = fnv1a("chat.login_req");
const MSGID_LOGIN_RES: u32 = fnv1a("chat.login_res");
const MSGID_CHAT_REQ: u32 = fnv1a("chat.chat_req");
const MSGID_CHAT_RES: u32 = fnv1a("chat.chat_res");
const MSGID_CHAT_NOTI: u32 = fnv1a("chat.chat_noti");

fn heartbeat(sub: u8) -> Bytes {
    Bytes::from(vec![0, 0, 0, 2, TYPE_HEARTBEAT, sub])
}

fn connect_accept() -> Bytes {
    let mut out = BytesMut::with_capacity(14);
    out.put_u32(10);
    out.put_u8(TYPE_CONNECT);
    out.put_u8(TUNNEL_LOBBY);
    out.put_u64(SERVER_SID);
    out.freeze()
}

fn data(msgid: u32, m: &impl Message) -> Bytes {
    let len = m.encoded_len();
    let mut out = BytesMut::with_capacity(18 + len);
    out.put_u32((14 + len) as u32);
    out.put_u8(TYPE_DATA);
    out.put_u8(TUNNEL_LOBBY);
    out.put_u64(SERVER_SID);
    out.put_u32(msgid);
    m.encode(&mut out).expect("capacity reserved");
    out.freeze()
}

// What the room keeps of a session: its queue, and the token that closes it.
// 방이 세션에 대해 갖는 것: 그 큐와, 세션을 닫는 토큰.
struct Peer {
    tx: mpsc::Sender<Bytes>,
    close: CancellationToken,
}

impl Peer {
    // A full queue closes the session instead of blocking the sender.
    // 큐가 차면 보내는 쪽을 막는 대신 세션을 닫는다.
    fn send(&self, f: Bytes) {
        if self.tx.try_send(f).is_err() {
            self.close.cancel();
        }
    }
}

// Every session with the LOBBY tunnel open.
// LOBBY 터널을 연 모든 세션.
#[derive(Default)]
struct Room {
    members: Mutex<HashMap<u64, Peer>>,
}

impl Room {
    fn deliver(&self, f: &Bytes) {
        let members = self.members.lock().unwrap();
        for peer in members.values() {
            peer.send(f.clone());
        }
    }
}

struct Shared {
    room: Room,
    next_session: AtomicU64,
    next_player_id: AtomicI32,
}

struct Session {
    id: u64,
    peer: Peer,
    shared: Arc<Shared>,
    in_room: bool,
    name: String,
    player_id: i32,
}

impl Session {
    // Returns false to close the connection.
    // 연결을 닫으려면 false를 반환한다.
    fn handle(&mut self, body: &[u8]) -> bool {
        let (kind, param) = (body[0], body[1]);
        if kind == TYPE_HEARTBEAT {
            match param {
                NOOP_REQ => self.peer.send(heartbeat(NOOP_RES)),
                PING_REQ => self.peer.send(heartbeat(PING_RES)),
                _ => {}
            }
            return true;
        }
        if param != TUNNEL_LOBBY || body.len() < 10 {
            return true;
        }
        if kind == TYPE_CONNECT {
            if !self.in_room {
                self.in_room = true;
                let peer = Peer {
                    tx: self.peer.tx.clone(),
                    close: self.peer.close.clone(),
                };
                self.shared
                    .room
                    .members
                    .lock()
                    .unwrap()
                    .insert(self.id, peer);
            }
            self.peer.send(connect_accept());
            return true;
        }
        // a DATA without msgid only refreshes liveness
        // msgid 없는 DATA는 생존 갱신일 뿐이다
        if kind != TYPE_DATA || !self.in_room || body.len() < 14 {
            return true;
        }
        let msgid = u32::from_be_bytes([body[10], body[11], body[12], body[13]]);
        let payload = &body[14..];
        match msgid {
            MSGID_LOGIN_REQ => {
                let Ok(req) = chat::LoginReq::decode(payload) else {
                    return false;
                };
                self.name = req.name;
                self.player_id = self.shared.next_player_id.fetch_add(1, Ordering::Relaxed) + 1;
                let res = chat::LoginRes {
                    error_code: 0,
                    player_id: Some(self.player_id),
                };
                self.peer.send(data(MSGID_LOGIN_RES, &res));
            }
            MSGID_CHAT_REQ => {
                let Ok(req) = chat::ChatReq::decode(payload) else {
                    return false;
                };
                self.peer
                    .send(data(MSGID_CHAT_RES, &chat::ChatRes { error_code: 0 }));
                let noti = chat::ChatNoti {
                    player_id: self.player_id,
                    name: self.name.clone(),
                    text: req.text,
                };
                self.shared.room.deliver(&data(MSGID_CHAT_NOTI, &noti));
            }
            _ => {}
        }
        true
    }
}

async fn read_loop(session: &mut Session, rd: OwnedReadHalf) {
    let mut r = BufReader::new(rd);
    loop {
        let Ok(n) = r.read_u32().await else {
            return;
        };
        if !(2..=MAX_FRAME).contains(&n) {
            return;
        }
        let mut body = vec![0u8; n as usize];
        if r.read_exact(&mut body).await.is_err() {
            return;
        }
        if !session.handle(&body) {
            return;
        }
    }
}

// Writes everything queued, then flushes once.
// 큐에 든 것을 모두 쓰고 한 번 flush한다.
async fn write_loop(mut rx: mpsc::Receiver<Bytes>, wr: OwnedWriteHalf) {
    let mut w = BufWriter::new(wr);
    while let Some(f) = rx.recv().await {
        if w.write_all(&f).await.is_err() {
            return;
        }
        while let Ok(f) = rx.try_recv() {
            if w.write_all(&f).await.is_err() {
                return;
            }
        }
        if w.flush().await.is_err() {
            return;
        }
    }
}

async fn serve(stream: TcpStream, shared: Arc<Shared>) {
    let _ = stream.set_nodelay(true);
    let (rd, wr) = stream.into_split();
    let (tx, rx) = mpsc::channel(MAX_SEND_QUEUE);
    let close = CancellationToken::new();
    let id = shared.next_session.fetch_add(1, Ordering::Relaxed);

    let writer_close = close.clone();
    let writer = tokio::spawn(async move {
        tokio::select! {
            _ = write_loop(rx, wr) => {}
            _ = writer_close.cancelled() => {}
        }
        writer_close.cancel();
    });

    let mut session = Session {
        id,
        peer: Peer {
            tx,
            close: close.clone(),
        },
        shared: shared.clone(),
        in_room: false,
        name: String::new(),
        player_id: 0,
    };
    tokio::select! {
        _ = read_loop(&mut session, rd) => {}
        _ = close.cancelled() => {}
    }
    close.cancel();
    shared.room.members.lock().unwrap().remove(&id);
    let _ = writer.await;
}

fn main() {
    let mut ip = String::from("127.0.0.1");
    let mut port: u16 = 18765;
    let mut threads: usize = 1;
    let args: Vec<String> = std::env::args().skip(1).collect();
    for pair in args.chunks(2) {
        match (pair[0].as_str(), pair.get(1)) {
            ("--ip", Some(v)) => ip = v.clone(),
            ("--port", Some(v)) => port = v.parse().unwrap_or(port),
            ("--threads", Some(v)) => threads = v.parse().unwrap_or(1).max(1),
            _ => {
                eprintln!("usage: rust_chat [--ip 127.0.0.1] [--port 18765] [--threads 1]");
                std::process::exit(1);
            }
        }
    }

    let rt = tokio::runtime::Builder::new_multi_thread()
        .worker_threads(threads)
        .enable_all()
        .build()
        .expect("runtime");
    rt.block_on(async move {
        let listener = TcpListener::bind((ip.as_str(), port)).await.expect("bind");
        let shared = Arc::new(Shared {
            room: Room::default(),
            next_session: AtomicU64::new(0),
            next_player_id: AtomicI32::new(0),
        });
        tokio::spawn(async move {
            loop {
                if let Ok((stream, _)) = listener.accept().await {
                    tokio::spawn(serve(stream, shared.clone()));
                }
            }
        });
        // tools/bench.sh stops the server with SIGINT
        // tools/bench.sh는 SIGINT로 서버를 멈춘다
        use tokio::signal::unix::{signal, SignalKind};
        let mut int = signal(SignalKind::interrupt()).expect("signal");
        let mut term = signal(SignalKind::terminate()).expect("signal");
        tokio::select! {
            _ = int.recv() => {}
            _ = term.recv() => {}
        }
    });
    std::process::exit(0);
}
