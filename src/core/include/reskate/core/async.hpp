#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <queue>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

namespace reskate::core {

enum class TaskLane : std::uint8_t {
    Cpu = 0,
    Io = 1,
};

enum class TaskState : std::uint8_t {
    Queued = 0,
    Running = 1,
    Completed = 2,
    Cancelled = 3,
    Failed = 4,
};

/// Shared progress and cancellation handle passed to background workers.
class TaskContext {
public:
    explicit TaskContext(std::stop_token stop_token);

    [[nodiscard]] bool is_cancelled() const noexcept;
    [[nodiscard]] std::stop_token stop_token() const noexcept { return stop_token_; }
    void set_progress(float fraction, std::string detail = {});
    [[nodiscard]] float progress() const noexcept;
    [[nodiscard]] std::string detail() const;

private:
    std::stop_token stop_token_;
    std::atomic<float> progress_{-1.0f};
    mutable std::mutex detail_mutex_;
    std::string detail_;
};

struct TaskSnapshot {
    std::uint64_t id = 0;
    std::string name;
    TaskLane lane = TaskLane::Cpu;
    TaskState state = TaskState::Queued;
    float progress = -1.0f;
    std::string detail;
};

/// Dual-lane (CPU + I/O) background task runner with UI-thread completion callbacks.
class TaskQueue {
public:
    explicit TaskQueue(std::size_t cpu_workers = 0, std::size_t io_workers = 2);
    ~TaskQueue();

    TaskQueue(const TaskQueue&) = delete;
    TaskQueue& operator=(const TaskQueue&) = delete;

    using WorkFn = std::function<bool(TaskContext&)>;
    using UiDoneFn = std::function<void(bool succeeded)>;

    /// Enqueues a background task and returns its unique task ID.
    std::uint64_t enqueue(std::string name, TaskLane lane, WorkFn work, UiDoneFn on_ui_done = {});

    /// Requests cancellation of a queued or running task.
    bool cancel(std::uint64_t task_id);

    /// Cancels all tasks and waits for worker threads to finish.
    void shutdown();

    /// Executes all pending UI-thread completion callbacks.
    std::size_t drain_ui_callbacks();

    /// Returns a snapshot of all tracked tasks.
    [[nodiscard]] std::vector<TaskSnapshot> snapshots() const;

    [[nodiscard]] std::size_t worker_count(TaskLane lane) const noexcept;

private:
    struct TaskEntry {
        std::uint64_t id = 0;
        std::string name;
        TaskLane lane = TaskLane::Cpu;
        std::atomic<TaskState> state{TaskState::Queued};
        std::stop_source stop_source;
        std::shared_ptr<TaskContext> context;
        WorkFn work;
        UiDoneFn on_ui_done;
    };

    struct LanePool {
        std::mutex mutex;
        std::condition_variable cv;
        std::queue<std::shared_ptr<TaskEntry>> queue;
        std::vector<std::jthread> workers;
        bool stopping = false;
    };

    void worker_loop(LanePool& pool);

    LanePool cpu_pool_;
    LanePool io_pool_;

    mutable std::mutex tasks_mutex_;
    std::vector<std::shared_ptr<TaskEntry>> tasks_;
    std::atomic<std::uint64_t> next_id_{1};

    std::mutex ui_mutex_;
    std::queue<std::function<void()>> ui_callbacks_;
};

}  // namespace reskate::core
