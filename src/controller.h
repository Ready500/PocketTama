#pragma once
#include "worker.h"
#include "jobs.h"
#include <QSettings>
#include <QThread>
#include <QUrl>
#include <QVariantList>

class Controller : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList profiles READ profiles NOTIFY changed)
    Q_PROPERTY(QVariantList models READ models CONSTANT)
    Q_PROPERTY(QVariantMap options READ options NOTIFY changed)
    Q_PROPERTY(bool loaded MEMBER loaded NOTIFY changed)
    Q_PROPERTY(bool switching MEMBER switching NOTIFY changed)
    Q_PROPERTY(bool canKeepDisplayOn MEMBER canKeepDisplayOn NOTIFY changed)
    Q_PROPERTY(QString currentId READ currentId NOTIFY changed)
    Q_PROPERTY(QString lastPet MEMBER lastPet NOTIFY changed)
    Q_PROPERTY(QString model MEMBER model NOTIFY changed)
    Q_PROPERTY(QString notice MEMBER notice NOTIFY changed)
    Q_PROPERTY(QString home READ home CONSTANT)
    Q_PROPERTY(QString documents READ documents CONSTANT)
    Q_PROPERTY(int frame MEMBER frame NOTIFY frameChanged)
    Q_PROPERTY(int backlog MEMBER backlog NOTIFY changed)
    Q_PROPERTY(bool paused MEMBER paused NOTIFY changed)
    Q_PROPERTY(bool displayOn READ displayIsOn NOTIFY displayChanged)
public:
    explicit Controller(const QString &root, QObject *parent = nullptr);
    ~Controller() override;
    QVariantList profiles() const;
    QVariantList models() const;
    QVariantMap options() const;
    QString currentId() const { return current; }
    QString home() const;
    QString documents() const;
    bool displayIsOn() const { return display; }
    QImage image() const { return lcd; }

    Q_INVOKABLE QUrl libraryPreview(const QString &key) const;
    Q_INVOKABLE void savePreview() const;
    Q_INVOKABLE void option(const QString &key, const QVariant &value);
    Q_INVOKABLE QVariantMap optionsFor(const QString &pet) const;
    Q_INVOKABLE void deviceOption(const QString &key, const QVariant &value);
    Q_INVOKABLE void setAgeBoost(bool enabled);
    Q_INVOKABLE void rememberPet(const QString &key);
    Q_INVOKABLE void forgetPet(const QString &key);
    Q_INVOKABLE void closeDevice();
    Q_INVOKABLE void resetDevice();
    Q_INVOKABLE void hardwareReset();
    Q_INVOKABLE bool resetProfile(const QString &id);
    Q_INVOKABLE void start(const QString &id);
    Q_INVOKABLE void add(const QString &path, const QString &device);
    Q_INVOKABLE void rename(const QString &id, const QString &name);
    Q_INVOKABLE void remove(const QString &id);
    Q_INVOKABLE QVariantList files(const QString &path) const;
    Q_INVOKABLE QString parentPath(const QString &path) const;
    Q_INVOKABLE QString guess(const QString &path) const;
    Q_INVOKABLE void save();
    Q_INVOKABLE void importSave(const QString &path);
    Q_INVOKABLE void exportSave(const QString &path);
    Q_INVOKABLE void installDlc(const QString &path);
    Q_INVOKABLE void setButtons(int mask);
    Q_INVOKABLE void togglePause();
    Q_INVOKABLE void keyBinding(int action, int key);
    Q_INVOKABLE bool bindSoftKeys(int left, int right);
    Q_INVOKABLE void setKeyTest(bool enabled) { testingKeys = enabled; }
    bool keyTestActive() const { return testingKeys; }
    Q_INVOKABLE void resetBindings();
    Q_INVOKABLE QString keyName(int key) const;
    void setActive(bool active);
    Q_INVOKABLE void setDisplayOn(bool on);

signals:
    void keyTestEvent(int qtCode, uint scanCode, uint virtualCode, bool pressed, bool repeat);
    void changed();
    void frameChanged();
    void displayChanged();
    void sessionOpened();
    void careRequested();
    void workRequested(const WorkerJob &job);

private:
    void startProfile(const QString &id, bool fresh);
    bool testingKeys = false;
    template<class Operation>
    void dispatch(Operation run)
    {
        emit workRequested([target = worker, run] { run(*target); });
    }
    void report(const QString &text);
    void applyOptions();
    void stopWorker();
    bool storeProfiles(const QVariantList &list);
    QVariantMap entry(const QString &id) const;

    QString root;
    QSettings settings;
    QVariantMap preferences;
    QVariantMap devicePreferences;
    QVariantList library;
    Worker *worker;
    QThread thread;
    QImage lcd;
    QString current, requested, model, notice, lastPet;
    int frame = 0, backlog = 0;
    bool display = true, loaded = false, paused = false, switching = false;
    bool canKeepDisplayOn = false;
    bool ageBoost = false;
};





