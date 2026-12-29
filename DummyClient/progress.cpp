#include "DummyClient/progress.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

progress_report::progress_report(const client_options& options)
    : rooms_(options.mode == client_mode::chat && (options.room_size > 0 || options.rooms > 0)),
      traffic_(options.mode != client_mode::idle)
{}

std::string progress_report::line(double elapsed_sec, const progress_totals& now, std::vector<double> latencies_ms)
{
    const double seconds = elapsed_sec - last_sec_;
    const auto rate = [seconds](std::size_t before, std::size_t after)
    {
        return seconds > 0 ? std::llround(static_cast<double>(after - before) / seconds) : 0;
    };

    std::ostringstream out;
    out << '[' << std::setw(4) << std::llround(elapsed_sec) << "s] connected " << now.connected << '/' << now.sessions;
    if (now.lost > 0)
    {
        out << " (" << now.lost << " lost)";
    }
    if (rooms_)
    {
        out << " | in rooms " << now.in_rooms << " | joins " << now.joins - last_.joins;
    }
    if (traffic_)
    {
        out << " | sent " << rate(last_.sent, now.sent) << "/s | received " << rate(last_.received, now.received)
            << "/s | ";
        if (latencies_ms.empty())
        {
            out << "p50 - p99 -";
        }
        else
        {
            std::sort(latencies_ms.begin(), latencies_ms.end());
            out << std::fixed << std::setprecision(1) << "p50 " << percentile(latencies_ms, 0.50) << " ms p99 "
                << percentile(latencies_ms, 0.99) << " ms";
        }
    }
    last_sec_ = elapsed_sec;
    last_ = now;
    return out.str();
}

std::string start_line(const client_options& options)
{
    std::ostringstream out;
    out << "start: " << options.sessions << " sessions -> " << options.ip << ':' << options.port << ", ";
    switch (options.mode)
    {
    case client_mode::chat:
    {
        if (options.room_size > 0)
        {
            out << "fixed rooms of " << options.room_size;
        }
        else if (options.rooms == 0)
        {
            out << "no rooms";
        }
        else
        {
            out << options.rooms << " rooms, ";
            if (options.chats_per_room == 0)
            {
                out << "never leaving";
            }
            else
            {
                out << options.chats_per_room << " lines per room";
            }
        }
        out << ", a line every " << options.interval_ms << " ms";
        break;
    }
    case client_mode::echo:
    {
        out << "echo of " << options.payload_bytes << " bytes, ";
        if (options.window == 0)
        {
            out << "one every " << options.interval_ms << " ms";
        }
        else
        {
            out << options.window << " in flight";
        }
        break;
    }
    case client_mode::idle:
    {
        out << "idle";
        break;
    }
    }
    if (options.duration_sec > 0)
    {
        out << ", for " << options.duration_sec << " s";
    }
    else
    {
        out << ", until Ctrl+C";
    }
    return out.str();
}

double percentile(const std::vector<double>& sorted, double p)
{
    if (sorted.empty())
    {
        return 0.0;
    }
    const auto rank = static_cast<std::size_t>(std::ceil(p * static_cast<double>(sorted.size())));
    return sorted[std::max<std::size_t>(rank, 1) - 1];
}
