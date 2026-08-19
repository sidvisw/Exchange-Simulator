#pragma once

#include <string>
#include <fstream>
#include <cstdio>

#include "macros.h"
#include "lf_queue.h"
#include "thread_utils.h"
#include "time_utils.h"

#ifndef LOGGER_ENABLE_DEBUG
#define LOGGER_ENABLE_DEBUG 1
#endif

namespace Common {
  // Maximum size of the lock free queue of data to be logged.
  constexpr size_t LOG_QUEUE_SIZE = 8 * 1024 * 1024;

  // Type of LogElement message.
  enum class LogType : int8_t {
    CHAR = 0,
    INTEGER = 1,
    LONG_INTEGER = 2,
    LONG_LONG_INTEGER = 3,
    UNSIGNED_INTEGER = 4,
    UNSIGNED_LONG_INTEGER = 5,
    UNSIGNED_LONG_LONG_INTEGER = 6,
    FLOAT = 7,
    DOUBLE = 8
  };

  enum class LogLevel : uint8_t {
    DEBUG = 0,
    INFO = 1,
    WARN = 2,
    ERROR = 3,
    FATAL = 4
  };

  // Represents a single and primitive log entry.
  struct LogElement {
    LogType type_ = LogType::CHAR;
    union {
      char c;
      int i;
      long l;
      long long ll;
      unsigned u;
      unsigned long ul;
      unsigned long long ull;
      float f;
      double d;
    } u_;
  };

  class Logger final {
  public:
    // Consumes from the lock free queue of log entries and writes to the output log file.
    auto flushQueue() noexcept {
      while (running_) {

        for (auto next = queue_.getNextToRead(); queue_.size() && next; next = queue_.getNextToRead()) {
          switch (next->type_) {
            case LogType::CHAR:
              file_ << next->u_.c;
              break;
            case LogType::INTEGER:
              file_ << next->u_.i;
              break;
            case LogType::LONG_INTEGER:
              file_ << next->u_.l;
              break;
            case LogType::LONG_LONG_INTEGER:
              file_ << next->u_.ll;
              break;
            case LogType::UNSIGNED_INTEGER:
              file_ << next->u_.u;
              break;
            case LogType::UNSIGNED_LONG_INTEGER:
              file_ << next->u_.ul;
              break;
            case LogType::UNSIGNED_LONG_LONG_INTEGER:
              file_ << next->u_.ull;
              break;
            case LogType::FLOAT:
              file_ << next->u_.f;
              break;
            case LogType::DOUBLE:
              file_ << next->u_.d;
              break;
          }
          queue_.updateReadIndex();
        }
        file_.flush();

        using namespace std::literals::chrono_literals;
        std::this_thread::sleep_for(10ms);
      }
    }

    explicit Logger(const std::string &file_name)
        : file_name_(file_name + ".log"), queue_(LOG_QUEUE_SIZE) {
      file_.open(file_name_); 
      ASSERT(file_.is_open(), "Could not open log file:" + file_name_);
      logger_thread_ = createAndStartThread(-1, "Common/Logger " + file_name_, [this]() { flushQueue(); });
      ASSERT(logger_thread_ != nullptr, "Failed to start Logger thread.");
    }

    ~Logger() {
      std::string time_str;
      std::cerr << Common::getCurrentTimeStr(&time_str) << " Flushing and closing Logger for " << file_name_ << std::endl;

      while (queue_.size()) {
        using namespace std::literals::chrono_literals;
        std::this_thread::sleep_for(1s);
      }
      running_ = false;
      logger_thread_->join();

      file_.close();
      std::cerr << Common::getCurrentTimeStr(&time_str) << " Logger for " << file_name_ << " exiting." << std::endl;
    }

    // Overloaded methods to write different log entry types to the lock free queue.
    // Creates a LogElement of the correct type and writes it to the lock free queue.
    auto pushValue(const LogElement &log_element) noexcept {
      *(queue_.getNextToWriteTo()) = log_element;
      queue_.updateWriteIndex();
    }

    auto pushValue(const char value) noexcept {
      pushValue(LogElement{LogType::CHAR, {.c = value}});
    }

    auto pushValue(const int value) noexcept {
      pushValue(LogElement{LogType::INTEGER, {.i = value}});
    }

    auto pushValue(const long value) noexcept {
      pushValue(LogElement{LogType::LONG_INTEGER, {.l = value}});
    }

    auto pushValue(const long long value) noexcept {
      pushValue(LogElement{LogType::LONG_LONG_INTEGER, {.ll = value}});
    }

    auto pushValue(const unsigned value) noexcept {
      pushValue(LogElement{LogType::UNSIGNED_INTEGER, {.u = value}});
    }

    auto pushValue(const unsigned long value) noexcept {
      pushValue(LogElement{LogType::UNSIGNED_LONG_INTEGER, {.ul = value}});
    }

    auto pushValue(const unsigned long long value) noexcept {
      pushValue(LogElement{LogType::UNSIGNED_LONG_LONG_INTEGER, {.ull = value}});
    }

    auto pushValue(const float value) noexcept {
      pushValue(LogElement{LogType::FLOAT, {.f = value}});
    }

    auto pushValue(const double value) noexcept {
      pushValue(LogElement{LogType::DOUBLE, {.d = value}});
    }

    auto pushValue(const char *value) noexcept {
      while (*value) {
        pushValue(*value);
        ++value;
      }
    }

    auto pushValue(const std::string &value) noexcept {
      pushValue(value.c_str());
    }

    // Parse the format string, substitute % with the variable number of arguments passed and write the string to the lock free queue.
    template<typename T, typename... A>
    auto log(const char *s, const T &value, A... args) noexcept {
      while (*s) {
        if (*s == '%') {
          if (UNLIKELY(*(s + 1) == '%')) { // to allow %% -> % escape character.
            ++s;
          } else {
            pushValue(value);
            log(s + 1, args...);
            return;
          }
        }
        pushValue(*s++);
      }
      FATAL("extra arguments provided to log()");
    }

    // Overload for case where no substitution in the string is necessary.
    // Note that this is overloading not specialization. gcc does not allow inline specializations.
    auto log(const char *s) noexcept {
      while (*s) {
        if (*s == '%') {
          if (UNLIKELY(*(s + 1) == '%')) { // to allow %% -> % escape character.
            ++s;
          } else {
            FATAL("missing arguments to log()");
          }
        }
        pushValue(*s++);
      }
    }

    auto log(LogLevel level, const std::string &msg) noexcept {
      std::string time_str;
      pushValue("[");
      pushValue(Common::getCurrentTimeStr(&time_str));
      pushValue("] ");
      pushValue(levelToString(level));
      pushValue(" ");
      pushValue(msg);
      pushValue("\n");
    }

    template<typename T, typename... A>
    auto log(LogLevel level, const char *s, const T &value, A... args) noexcept {
      std::string time_str;
      pushValue("[");
      pushValue(Common::getCurrentTimeStr(&time_str));
      pushValue("] ");
      pushValue(levelToString(level));
      pushValue(" ");
      log(s, value, args...);
      pushValue("\n");
    }

    auto log(LogLevel level, const char *s) noexcept {
      std::string time_str;
      pushValue("[");
      pushValue(Common::getCurrentTimeStr(&time_str));
      pushValue("] ");
      pushValue(levelToString(level));
      pushValue(" ");
      log(s);
      pushValue("\n");
    }

    auto debug(const std::string &msg) noexcept {
#if LOGGER_ENABLE_DEBUG
      log(LogLevel::DEBUG, msg);
#endif
    }

    template<typename... A>
    auto debug(const char *s, A... args) noexcept {
#if LOGGER_ENABLE_DEBUG
      log(LogLevel::DEBUG, s, args...);
#endif
    }

    auto info(const std::string &msg) noexcept {
      log(LogLevel::INFO, msg);
    }

    template<typename... A>
    auto info(const char *s, A... args) noexcept {
      log(LogLevel::INFO, s, args...);
    }

    auto warn(const std::string &msg) noexcept {
      log(LogLevel::WARN, msg);
    }

    template<typename... A>
    auto warn(const char *s, A... args) noexcept {
      log(LogLevel::WARN, s, args...);
    }

    auto error(const std::string &msg) noexcept {
      log(LogLevel::ERROR, msg);
    }

    template<typename... A>
    auto error(const char *s, A... args) noexcept {
      log(LogLevel::ERROR, s, args...);
    }

    auto fatal(const std::string &msg) noexcept {
      log(LogLevel::FATAL, msg);
    }

    template<typename... A>
    auto fatal(const char *s, A... args) noexcept {
      log(LogLevel::FATAL, s, args...);
    }

    Logger() = delete;
    Logger(const Logger &) = delete;
    Logger(const Logger &&) = delete;
    Logger &operator=(const Logger &) = delete;
    Logger &operator=(const Logger &&) = delete;

  private:
    static auto levelToString(LogLevel level) noexcept -> const char * {
      switch (level) {
        case LogLevel::DEBUG:
          return "DEBUG";
        case LogLevel::INFO:
          return "INFO";
        case LogLevel::WARN:
          return "WARN";
        case LogLevel::ERROR:
          return "ERROR";
        case LogLevel::FATAL:
          return "FATAL";
      }
      return "UNKNOWN";
    }

    // File to which the log entries will be written.
    const std::string file_name_;
    std::ofstream file_;

    // Lock free queue of log elements from main logging thread to background formatting and disk writer thread.
    LFQueue<LogElement> queue_;
    std::atomic<bool> running_ = {true};

    // Background logging thread.
    std::thread *logger_thread_ = nullptr;
  };
}
