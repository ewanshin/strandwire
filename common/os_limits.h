#pragma once

// Limits the operating system puts on the server. All platform-specific code of this kind lives in
// this one header, so ServerLib and common/lpn stay free of platform branches.
//
// 운영체제가 서버에 거는 한도. 이런 플랫폼별 코드는 이 헤더 하나에 모은다. 그래서 ServerLib와
// common/lpn에는 플랫폼 분기가 없다.

#include <fstream>
#include <optional>
#include <string>

#if defined(__APPLE__)
#include <sys/sysctl.h>
#include <sys/types.h>
#endif
#if defined(__APPLE__) || defined(__linux__)
#include <sys/resource.h>
#endif

namespace os_limits
{

// The longest listen queue the OS allows: the kernel cuts a larger listen() backlog down to it,
// and connections beyond the queue are reset. Linux: net.core.somaxconn. macOS: kern.ipc.somaxconn
// (128 by default). std::nullopt when it cannot be read or the OS has no such cap (Windows).
//
// OS가 허용하는 가장 긴 listen 큐. 커널은 이보다 큰 listen() backlog를 이 값으로 자르고, 큐를 넘친
// 연결은 reset된다. Linux: net.core.somaxconn. macOS: kern.ipc.somaxconn(기본 128). 읽을 수
// 없거나 OS에 그런 한도가 없으면(Windows) std::nullopt.
inline std::optional<int> listen_backlog_limit()
{
#if defined(__APPLE__)
    int value = 0;
    std::size_t size = sizeof(value);
    if (sysctlbyname("kern.ipc.somaxconn", &value, &size, nullptr, 0) != 0 || value < 1)
        return std::nullopt;
    return value;
#elif defined(__linux__)
    std::ifstream file("/proc/sys/net/core/somaxconn");
    int value = 0;
    if (!(file >> value) || value < 1)
        return std::nullopt;
    return value;
#else
    return std::nullopt;
#endif
}

// How many files (sockets included) this process may have open: the soft RLIMIT_NOFILE, what
// `ulimit -n` shows. 256 on a stock macOS shell. std::nullopt when unlimited or not applicable
// (Windows).
//
// 이 프로세스가 열 수 있는 파일(소켓 포함)의 수. soft RLIMIT_NOFILE이며 `ulimit -n`이 보여 주는
// 값이다. 기본 설정의 macOS 셸에서는 256. 무제한이거나 해당 없으면(Windows) std::nullopt.
inline std::optional<long long> open_files_limit()
{
#if defined(__APPLE__) || defined(__linux__)
    rlimit lim{};
    if (getrlimit(RLIMIT_NOFILE, &lim) != 0 || lim.rlim_cur == RLIM_INFINITY)
        return std::nullopt;
    return static_cast<long long>(lim.rlim_cur);
#else
    return std::nullopt;
#endif
}

// Name of the OS setting behind listen_backlog_limit(), for error messages.
// listen_backlog_limit() 뒤의 OS 설정 이름. 오류 메시지용이다.
inline std::string listen_backlog_limit_name()
{
#if defined(__APPLE__)
    return "kern.ipc.somaxconn";
#elif defined(__linux__)
    return "net.core.somaxconn";
#else
    return "";
#endif
}

} // namespace os_limits
