#pragma once

// The text DummyClient logs while it runs: one line at the start and one every --report-sec seconds, whatever the
// session count. Apart from main.cpp so dummy_client_test can check it without a server.
//
// DummyClient가 도는 동안 로그하는 글: 시작할 때 한 줄, 그 뒤 --report-sec초마다 한 줄. 세션 수와 상관없다. 서버
// 없이 dummy_client_test가 확인할 수 있도록 main.cpp에서 떼어 둔다.

#include <cstddef>
#include <string>
#include <vector>

#include "DummyClient/client_options.h"

// Sums over every session since the start of the run, except connected and in_rooms, which are as of now.
// 실행을 시작한 뒤 모든 세션의 합. connected와 in_rooms는 지금의 값이다.
struct progress_totals
{
    std::size_t sessions = 0;
    // logged in (chat) or tunnel open (echo, idle), and not closed since
    // 로그인했거나(chat) 터널이 열렸고(echo, idle) 그 뒤로 닫히지 않은 세션
    std::size_t connected = 0;
    // closed by the server or by an error, a failed connect included
    // 서버나 오류가 닫은 세션. 연결 실패도 센다
    std::size_t lost = 0;
    std::size_t in_rooms = 0;
    std::size_t joins = 0;
    // chat lines, or DATA payloads in echo mode
    // 채팅 줄, echo 모드에서는 DATA 페이로드
    std::size_t sent = 0;
    std::size_t received = 0;
};

// Turns totals into one line about the time since the previous one.
// 합계를 앞 줄 이후의 시간에 대한 한 줄로 바꾼다.
class progress_report
{
public:
    explicit progress_report(const client_options& options);

    // latencies_ms: the samples taken since the previous line, in any order
    // latencies_ms: 앞 줄 이후에 얻은 표본. 순서는 상관없다
    std::string line(double elapsed_sec, const progress_totals& now, std::vector<double> latencies_ms);

private:
    // chat with rooms: the line has "in rooms" and "joins"
    // 방이 있는 chat: 줄에 "in rooms"와 "joins"가 들어간다
    bool rooms_;
    // not idle: the line has the rates and the latency
    // idle이 아님: 줄에 속도와 지연이 들어간다
    bool traffic_;
    double last_sec_ = 0;
    progress_totals last_;
};

// What this run is going to do.
// 이번 실행이 무엇을 할지.
std::string start_line(const client_options& options);

// Nearest-rank percentile of sorted samples; 0 when there are none.
// 정렬한 표본의 nearest-rank 백분위수. 표본이 없으면 0.
double percentile(const std::vector<double>& sorted, double p);
