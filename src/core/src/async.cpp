#include "reskate/core/async.hpp"

#include <algorithm>

namespace reskate::core {

TaskContext::TaskContext(std::stop_token stop_token)
    : stop_token_(std::move(stop_token)) {}

bool TaskContext::is_cancelled() const noexcept {
    return stop_token_.stop_requested();
}

void TaskContext::set_progress(float fraction, std::string detail) {
    progress_.store(std::clamp(fraction, 0.0f, 1.0f), std::memory_order_relaxed);
    std::scoped_lock lock(detail_mutex_);
    detail_ = std::move(detail);
}

float TaskContext::progress() const noexcept {
    return progress_.load(std::memory_order_relaxed);
}

std::string TaskContext::detail() const {
    std::scoped_lock lock(detail_mutex_);
    return detail_;
}

TaskQueue::TaskQueue(std::size_t cpu_workers, std::size_t io_workers) {
    if (cpu_workers == 0) {
        const auto hw = std::thread::hardware_concurrency();
        cpu_workers = hw > 2 ? static_cast<std::size_t>(hw - 1) : 2;
    }
    if (io_workers == 0) {
        io_workers = 1;
    }

    for (std::size_t i = 0; i < cpu_workers; ++i) {
        cpu_pool_.workers.emplace_back([this]() { worker_loop(cpu_pool_); });
    }
    for (std::size_t i = 0; i < io_workers; ++i) {
        io_pool_.workers.emplace_back([this]() { worker_loop(io_pool_); });
    }
}

TaskQueue::~TaskQueue() {
    shutdown();
}

std::uint64_t TaskQueue::enqueue(std::string name, TaskLane lane, WorkFn work, UiDoneFn on_ui_done) {
    auto entry = std::make_shared<TaskEntry>();
    entry->id = next_id_.fetch_add(1, std::memory_order_relaxed);
    entry->name = std::move(name);
    entry->lane = lane;
    entry->context = std::make_shared<TaskContext>(entry->stop_source.get_token());
    entry->work = std::move(work);
    entry->on_ui_done = std::move(on_ui_done);

    {
        std::scoped_lock lock(tasks_mutex_);
        tasks_.push_back(entry);
    }

    LanePool& pool = (lane == TaskLane::Io) ? io_pool_ : cpu_pool_;
    {
        std::scoped_lock lock(pool.mutex);
        pool.queue.push(entry);
    }
    pool.cv.notify_one();
    return entry->id;
}

bool TaskQueue::cancel(std::uint64_t task_id) {
    std::scoped_lock lock(tasks_mutex_);
    for (auto& task : tasks_) {
        if (task->id == task_id) {
            task->stop_source.request_stop();
            return true;
        }
    }
    return false;
}

void TaskQueue::shutdown() {
    {
        std::scoped_lock lock(tasks_mutex_);
        for (auto& task : tasks_) {
            task->stop_source.request_stop();
        }
    }

    auto stop_pool = [](LanePool& pool) {
        {
            std::scoped_lock lock(pool.mutex);
            pool.stopping = true;
        }
        pool.cv.notify_all();
        pool.workers.clear();
    };

    stop_pool(cpu_pool_);
    stop_pool(io_pool_);
}

std::size_t TaskQueue::drain_ui_callbacks() {
    std::queue<std::function<void()>> pending;
    {
        std::scoped_lock lock(ui_mutex_);
        std::swap(pending, ui_callbacks_);
    }

    std::size_t count = 0;
    while (!pending.empty()) {
        auto cb = std::move(pending.front());
        pending.pop();
        if (cb) {
            cb();
        }
        ++count;
    }
    return count;
}

std::vector<TaskSnapshot> TaskQueue::snapshots() const {
    std::scoped_lock lock(tasks_mutex_);
    std::vector<TaskSnapshot> out;
    out.reserve(tasks_.size());
    for (const auto& task : tasks_) {
        TaskSnapshot snap;
        snap.id = task->id;
        snap.name = task->name;
        snap.lane = task->lane;
        snap.state = task->state.load(std::memory_order_relaxed);
        snap.progress = task->context->progress();
        snap.detail = task->context->detail();
        out.push_back(std::move(snap));
    }
    return out;
}

std::size_t TaskQueue::worker_count(TaskLane lane) const noexcept {
    return (lane == TaskLane::Io) ? io_pool_.workers.size() : cpu_pool_.workers.size();
}

void TaskQueue::worker_loop(LanePool& pool) {
    while (true) {
        std::shared_ptr<TaskEntry> task;
        {
            std::unique_lock lock(pool.mutex);
            pool.cv.wait(lock, [&pool]() { return pool.stopping || !pool.queue.empty(); });
            if (pool.stopping && pool.queue.empty()) {
                return;
            }
            task = std::move(pool.queue.front());
            pool.queue.pop();
        }

        if (task->context->is_cancelled()) {
            task->state.store(TaskState::Cancelled, std::memory_order_relaxed);
            continue;
        }

        task->state.store(TaskState::Running, std::memory_order_relaxed);
        bool ok = false;
        try {
            ok = task->work ? task->work(*task->context) : true;
        } catch (...) {
            ok = false;
        }

        if (task->context->is_cancelled()) {
            task->state.store(TaskState::Cancelled, std::memory_order_relaxed);
        } else {
            task->state.store(ok ? TaskState::Completed : TaskState::Failed, std::memory_order_relaxed);
        }

        if (task->on_ui_done) {
            std::scoped_lock lock(ui_mutex_);
            ui_callbacks_.push([cb = task->on_ui_done, ok]() { cb(ok); });
        }
    }
}

}  // namespace reskate::core
