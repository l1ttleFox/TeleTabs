#pragma once
#include <QWidget>
#include <memory>

class Pane final : public QWidget {
    struct Native;
    std::unique_ptr<Native> native;
    void resizeEvent(QResizeEvent *) override;
    void showEvent(QShowEvent *) override;
    void fit();

  public:
    explicit Pane(QWidget *parent = nullptr);
    ~Pane() override;
    static bool supported();
    bool connectWindow(const QString &program, qint64 pid);
    bool attached() const;
    bool detach();
};
