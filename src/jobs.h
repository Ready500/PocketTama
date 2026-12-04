#pragma once
#include <functional>
#include <QMetaType>
using WorkerJob = std::function<void()>;
Q_DECLARE_METATYPE(WorkerJob)
