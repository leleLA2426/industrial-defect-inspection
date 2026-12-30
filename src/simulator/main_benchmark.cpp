#include "VirtualLineSimulator.h"
#include <QCoreApplication>
#include <iostream>

// 命令行进程可以阻塞等待。Qt Widgets 接入时改为监听 finished 信号。
int main(int argc, char** argv) try
{
    QCoreApplication app(argc, argv);
    if (argc != 2) {
        std::cerr << "Usage: line_benchmark plan.json\n";
        return 2;
    }
    VirtualLineSimulator simulation(loadBenchmarkPlan(app.arguments().at(1)));
    simulation.start();
    simulation.wait();
    if (!simulation.errorString().isEmpty())
        throw std::runtime_error(simulation.errorString().toStdString());
    for (const auto& result : simulation.results()) {
        std::cout << result.name.toStdString() << " processed=" << result.processed
                  << " dropped=" << result.dropped << " fps=" << result.fps
                  << " mean_ms=" << result.meanMs << " p95_ms=" << result.p95Ms
                  << " boxes=" << result.boxes << " paired_delta=" << result.boxDelta << '\n';
    }
    std::cout << simulation.reportDirectory().toStdString() << '\n';
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
