#pragma once

// Module logger for DummyClient (one logger singleton per module).
// Started and shut down from main(). The final statistics line stays on std::cout because
// scripts parse it.
//
// DummyClient의 모듈 로거 (모듈마다 로거 싱글턴 하나).
// main()에서 시작하고 종료한다. 마지막 통계 줄은 스크립트가 파싱하므로 std::cout에 남는다.

#include "wirecore/logging/logger.h"

class client_logger
{
public:
    static wirecore::logging::logger& instance()
    {
        static wirecore::logging::logger logger;
        return logger;
    }
};

#define client_log ::client_logger::instance()
