#pragma once

#include "holonight_packages_application/work_runner.h"

#include <QObject>

// The GUI's WorkRunner (deterministic-advisor DESIGN 7): `work` on the global thread pool, `done` posted back to the
// thread that owns this object. A pending `done` is dropped when the runner is destroyed.
class QtConcurrentWorkRunner final : public QObject, public holonight_packages_application::WorkRunner {
  Q_OBJECT

 public:
  explicit QtConcurrentWorkRunner(QObject* parent = nullptr);

  void run(std::function<void()> work, std::function<void()> done) override;
};
