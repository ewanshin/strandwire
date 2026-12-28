// Comparison server for docs/benchmark.md, written the way Go usually writes a chat server: a reader
// and a writer goroutine per connection, a room under a mutex, and a buffered channel per session that
// the writer drains into a bufio.Writer. It speaks only what DummyClient needs
// (docs/specs/bench-servers.md).
//
// docs/benchmark.md의 비교 서버. Go가 채팅 서버를 흔히 쓰는 방식으로 쓴다: 연결마다 읽기·쓰기 goroutine,
// mutex 아래의 방, 세션마다 버퍼 채널 하나. 쓰기 goroutine이 채널을 bufio.Writer로 비운다.
// DummyClient에 필요한 것만 말한다(docs/specs/bench-servers.md).
package main

import (
	"bufio"
	"encoding/binary"
	"flag"
	"fmt"
	"hash/fnv"
	"io"
	"net"
	"os"
	"os/signal"
	"runtime"
	"strconv"
	"sync"
	"sync/atomic"
	"syscall"

	"google.golang.org/protobuf/proto"

	"benchchat/chatpb"
)

const (
	typeConnect   = 1
	typeData      = 3
	typeHeartbeat = 6
	pingReq       = 1
	pingRes       = 2
	noopReq       = 3
	noopRes       = 4
	tunnelLobby   = 11
	// 0.0.11.1
	serverSid = 0x0000_0000_000B_0001
	maxFrame  = 1 << 20
	// the limit NetworkServer (see tag v1.1.0) had when they were compared
	// 비교할 때 NetworkServer(v1.1.0 태그 참고)가 쓰던 한도
	maxSendQueue = 256
)

func msgid(name string) uint32 {
	h := fnv.New32a()
	h.Write([]byte(name))
	return h.Sum32()
}

var (
	msgidLoginReq = msgid("chat.login_req")
	msgidLoginRes = msgid("chat.login_res")
	msgidChatReq  = msgid("chat.chat_req")
	msgidChatRes  = msgid("chat.chat_res")
	msgidChatNoti = msgid("chat.chat_noti")
)

func heartbeat(sub byte) []byte {
	return []byte{0, 0, 0, 2, typeHeartbeat, sub}
}

func connectAccept() []byte {
	out := make([]byte, 14)
	binary.BigEndian.PutUint32(out, 10)
	out[4] = typeConnect
	out[5] = tunnelLobby
	binary.BigEndian.PutUint64(out[6:], serverSid)
	return out
}

func data(id uint32, m proto.Message) []byte {
	body, err := proto.Marshal(m)
	if err != nil {
		panic(err)
	}
	out := make([]byte, 18, 18+len(body))
	binary.BigEndian.PutUint32(out, uint32(14+len(body)))
	out[4] = typeData
	out[5] = tunnelLobby
	binary.BigEndian.PutUint64(out[6:], serverSid)
	binary.BigEndian.PutUint32(out[14:], id)
	return append(out, body...)
}

type session struct {
	conn     net.Conn
	out      chan []byte
	done     chan struct{}
	once     sync.Once
	name     string
	playerID int32
	inRoom   bool
}

// Every session with the LOBBY tunnel open.
// LOBBY 터널을 연 모든 세션.
type room struct {
	mu      sync.RWMutex
	members map[*session]struct{}
}

func (r *room) join(s *session) {
	r.mu.Lock()
	r.members[s] = struct{}{}
	r.mu.Unlock()
}

func (r *room) leave(s *session) {
	r.mu.Lock()
	delete(r.members, s)
	r.mu.Unlock()
}

// Sessions whose queue is full are closed after the lock is released: close() takes the lock again
// in leave().
//
// 큐가 찬 세션은 잠금을 푼 뒤에 닫는다. close()가 leave()에서 다시 잠금을 잡기 때문이다.
func (r *room) deliver(f []byte) {
	var full []*session
	r.mu.RLock()
	for s := range r.members {
		if !s.trySend(f) {
			full = append(full, s)
		}
	}
	r.mu.RUnlock()
	for _, s := range full {
		s.close()
	}
}

var (
	lobby        = room{members: make(map[*session]struct{})}
	nextPlayerID atomic.Int32
)

// Any goroutine. A full queue closes the session instead of blocking the sender.
// 아무 goroutine. 큐가 차면 보내는 쪽을 막는 대신 세션을 닫는다.
func (s *session) send(f []byte) {
	if !s.trySend(f) {
		s.close()
	}
}

// Queues f without blocking. Returns false when the queue is full.
// f를 막히지 않고 큐에 넣는다. 큐가 차면 false를 반환한다.
func (s *session) trySend(f []byte) bool {
	select {
	case s.out <- f:
		return true
	default:
		return false
	}
}

func (s *session) close() {
	s.once.Do(func() {
		lobby.leave(s)
		s.conn.Close()
		close(s.done)
	})
}

// Writes everything queued, then flushes once.
// 큐에 든 것을 모두 쓰고 한 번 flush한다.
func (s *session) writeLoop() {
	w := bufio.NewWriter(s.conn)
	for {
		select {
		case f := <-s.out:
			w.Write(f)
		drain:
			for {
				select {
				case f := <-s.out:
					w.Write(f)
				default:
					break drain
				}
			}
			if err := w.Flush(); err != nil {
				s.close()
				return
			}
		case <-s.done:
			return
		}
	}
}

func (s *session) readLoop() {
	defer s.close()
	r := bufio.NewReader(s.conn)
	var header [4]byte
	for {
		if _, err := io.ReadFull(r, header[:]); err != nil {
			return
		}
		n := binary.BigEndian.Uint32(header[:])
		if n < 2 || n > maxFrame {
			return
		}
		body := make([]byte, n)
		if _, err := io.ReadFull(r, body); err != nil {
			return
		}
		if !s.handle(body) {
			return
		}
	}
}

// Returns false to close the connection.
// 연결을 닫으려면 false를 반환한다.
func (s *session) handle(body []byte) bool {
	typ, param := body[0], body[1]
	if typ == typeHeartbeat {
		switch param {
		case noopReq:
			s.send(heartbeat(noopRes))
		case pingReq:
			s.send(heartbeat(pingRes))
		}
		return true
	}
	if param != tunnelLobby || len(body) < 10 {
		return true
	}
	if typ == typeConnect {
		if !s.inRoom {
			s.inRoom = true
			lobby.join(s)
		}
		s.send(connectAccept())
		return true
	}
	// a DATA without msgid only refreshes liveness
	// msgid 없는 DATA는 생존 갱신일 뿐이다
	if typ != typeData || !s.inRoom || len(body) < 14 {
		return true
	}
	id := binary.BigEndian.Uint32(body[10:])
	payload := body[14:]
	switch id {
	case msgidLoginReq:
		var req chatpb.LoginReq
		if proto.Unmarshal(payload, &req) != nil {
			return false
		}
		s.name = req.GetName()
		s.playerID = nextPlayerID.Add(1)
		s.send(data(msgidLoginRes, &chatpb.LoginRes{ErrorCode_: proto.Int32(0), PlayerId: proto.Int32(s.playerID)}))
	case msgidChatReq:
		var req chatpb.ChatReq
		if proto.Unmarshal(payload, &req) != nil {
			return false
		}
		s.send(data(msgidChatRes, &chatpb.ChatRes{ErrorCode_: proto.Int32(0)}))
		lobby.deliver(data(msgidChatNoti, &chatpb.ChatNoti{
			PlayerId: proto.Int32(s.playerID),
			Name:     proto.String(s.name),
			Text:     proto.String(req.GetText()),
		}))
	}
	return true
}

func main() {
	ip := flag.String("ip", "127.0.0.1", "listen address")
	port := flag.Int("port", 18765, "listen port")
	threads := flag.Int("threads", 1, "GOMAXPROCS")
	flag.Parse()
	if *threads < 1 {
		*threads = 1
	}
	runtime.GOMAXPROCS(*threads)

	// A background job of a non-interactive shell starts with SIGINT ignored, and Go keeps it ignored
	// unless asked; tools/bench.sh stops the server with SIGINT.
	//
	// 비대화형 셸의 백그라운드 작업은 SIGINT가 무시된 채로 시작하고, Go는 요청이 없으면 그대로 둔다.
	// tools/bench.sh는 SIGINT로 서버를 멈춘다.
	stop := make(chan os.Signal, 1)
	signal.Notify(stop, syscall.SIGINT, syscall.SIGTERM)
	go func() {
		<-stop
		os.Exit(0)
	}()

	ln, err := net.Listen("tcp", net.JoinHostPort(*ip, strconv.Itoa(*port)))
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(2)
	}
	for {
		conn, err := ln.Accept()
		if err != nil {
			continue
		}
		// Go turns TCP_NODELAY on by default; say it to match the spec.
		// Go는 TCP_NODELAY를 기본으로 켠다. 스펙에 맞춰 명시한다.
		conn.(*net.TCPConn).SetNoDelay(true)
		s := &session{conn: conn, out: make(chan []byte, maxSendQueue), done: make(chan struct{})}
		go s.writeLoop()
		go s.readLoop()
	}
}
