#pragma once
// THREADING MODEL
// ---------------
// The engine core (RiskGate, OrderPipeline, PaperBroker, PnlTracker and anything holding
// them) is NOT thread-safe and must only ever be touched from ONE thread. Websocket, HTTP
// and strategy threads must not call into it directly; they hand work to an EngineThread,
// which runs every task serially, in FIFO order, on its own worker thread:
//
//     EngineThread eng;
//     eng.post([&]{ gate.on_pnl(pnl, now); });                    // fire and forget
//     auto d = eng.call([&]{ return pipeline.submit(o, now); });  // block for the result
//     auto f = eng.submit([&]{ return gate.snapshot(now); });     // std::future
//
// Rules: (1) core objects are created before and outlive the EngineThread, and are only
// used inside tasks (or before the thread starts / after stop()); (2) never call call()
// from inside a task (deadlock) - use post() or just call directly; (3) tasks must not
// block on I/O for long, since all callers queue behind them; (4) injected time (`now`) is
// captured by the producer, so ordering is the queue order. Stateless-but-shared sinks
// (SqliteEventLog) have their own internal mutex and may be used from any thread.
#include <condition_variable>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <type_traits>
#include <utility>

namespace trendline {

class EngineThread {
 public:
  EngineThread() : worker_([this] { run(); }) {}
  ~EngineThread() { stop(); }
  EngineThread(const EngineThread&) = delete;
  EngineThread& operator=(const EngineThread&) = delete;

  // Enqueue a task. Returns false if the thread has been stopped (task is dropped).
  bool post(std::function<void()> task) {
    {
      std::lock_guard<std::mutex> lk(mu_);
      if (stopping_) return false;
      q_.push_back(std::move(task));
    }
    cv_.notify_one();
    return true;
  }

  // Enqueue a task and get its result as a future. If stopped, the future holds a
  // std::future_error (broken_promise).
  template <class F>
  auto submit(F&& f) -> std::future<std::invoke_result_t<F>> {
    using R = std::invoke_result_t<F>;
    auto task = std::make_shared<std::packaged_task<R()>>(std::forward<F>(f));
    auto fut = task->get_future();
    post([task] { (*task)(); });  // dropped task => packaged_task destroyed => broken_promise
    return fut;
  }

  // Run on the engine thread and wait. Must not be called from the engine thread itself.
  template <class F>
  auto call(F&& f) -> std::invoke_result_t<F> {
    return submit(std::forward<F>(f)).get();
  }

  bool on_engine_thread() const { return std::this_thread::get_id() == worker_.get_id(); }

  // Drain queued tasks, then join. Idempotent.
  void stop() {
    {
      std::lock_guard<std::mutex> lk(mu_);
      stopping_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable() && !on_engine_thread()) worker_.join();
  }

 private:
  void run() {
    for (;;) {
      std::function<void()> task;
      {
        std::unique_lock<std::mutex> lk(mu_);
        cv_.wait(lk, [this] { return stopping_ || !q_.empty(); });
        if (q_.empty()) return;  // stopping and drained
        task = std::move(q_.front());
        q_.pop_front();
      }
      task();
    }
  }

  std::mutex mu_;
  std::condition_variable cv_;
  std::deque<std::function<void()>> q_;
  bool stopping_ = false;
  std::thread worker_;  // last: starts after the other members are initialised
};

}  // namespace trendline
