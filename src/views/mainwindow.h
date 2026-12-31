// SPDX-License-Identifier: MIT
#pragma once

#include "core/cleaner.h"
#include "core/model.h"
#include "core/scanners.h"
#include "core/util.h"

#include "base/thread_pool.h"
#include "ui/window.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cutefish::ui {
class AboutDialog;
class Menu;
class Toast;
} // namespace cutefish::ui

namespace views {

class MainWindow
{
public:
    // Without a fixed context the app samples running processes again on
    // every scan; tests pass their own context.
    explicit MainWindow(std::optional<core::ScanContext> context = std::nullopt);
    ~MainWindow();

    cutefish::ui::Window& window() { return m_window; }
    void show();

    // Scanning.
    void startScan();
    void scanNow();
    void rescanCategory(const std::string& id);
    bool isScanning() const { return m_scanning; }
    bool isBusy() const { return m_scanning || m_working; }
    bool isCleaning() const { return m_cleaning; }

    // Pages.
    void showPage(const std::string& key);
    void goBack();
    const std::string& currentPage() const { return m_current; }

    // Selection, keyed by "<category>/<item>".
    void setSelected(const std::string& key, bool value);
    void selectWhere(const std::function<bool(const core::Category&, const core::Item&)>& predicate);
    void setChoice(const std::string& key, int index);
    void toggleCategory(const std::string& categoryId, bool value);
    void setCategorySelected(const std::string& categoryId, bool value);
    const std::map<std::string, bool>& selected() const { return m_selected; }
    const std::map<std::string, int>& choices() const { return m_choices; }

    // State queries.
    const std::map<std::string, core::Category>& categories() const { return m_categories; }
    const core::Category* category(const std::string& id) const;
    const core::Item* item(const std::string& categoryId, const std::string& itemId) const;
    int choiceFor(const std::string& key, const core::Item& item) const;
    uint64_t selectedSize(const std::string& categoryId) const;
    uint64_t totalSelectedSize() const;
    std::pair<int, int> selectionState(const core::Category& category) const;
    std::string selectionWord(const core::Category& category) const;
    std::vector<core::FileSystem> disks() const { return m_disks; }

    // Actions.
    void confirmClean();
    void runClean(const core::Plan& plan);
    void applySetting(const std::string& categoryId, const std::string& settingId, const std::string& value);
    void showAbout();
    void showMessage(const std::string& text, std::chrono::milliseconds timeout = std::chrono::milliseconds(7000));

    // Result of a scan, usable from any thread.
    core::ScanContext freshContext() const;

private:
    class Root;
    class Sidebar;
    class SidebarRow;
    class HeaderContent;
    class OverviewPage;
    class CategoryPage;

    class ConfirmDialog
    {
    public:
        ConfirmDialog(MainWindow* owner, const core::Plan& plan);
        ~ConfirmDialog();
        void show();
        void close();
        struct Impl;

    private:
        std::unique_ptr<Impl> m_impl;
    };

    class ProgressDialog
    {
    public:
        ProgressDialog(MainWindow* owner, const core::Plan& plan);
        ~ProgressDialog();
        void show();
        void append(const std::string& line);
        void finish(uint64_t freed, const std::vector<std::string>& errors);
        bool isShown() const;
        void close();
        struct Impl;

    private:
        std::unique_ptr<Impl> m_impl;
    };

    void startScanFor(const std::string& only);
    void onCategory(core::Category category);
    void onScanDone();
    void rebuildPage();
    void refreshSidebar();
    void refreshChrome();
    void updateSelection();
    void progressDialogClosed();
    double sidebarWidth() const;
    void setSidebarWidth(double width);

    std::unique_ptr<cutefish::ui::Menu> m_menu;
    cutefish::ui::Window m_window;
    std::unique_ptr<cutefish::ui::Toast> m_toast;
    Root* m_root = nullptr;
    std::unique_ptr<ConfirmDialog> m_confirmDialog;
    std::unique_ptr<ProgressDialog> m_progressDialog;
    std::unique_ptr<cutefish::ui::AboutDialog> m_aboutDialog;

    std::optional<core::ScanContext> m_fixedContext;
    std::map<std::string, core::Category> m_categories;
    std::map<std::string, bool> m_selected;
    std::map<std::string, int> m_choices;
    std::vector<core::FileSystem> m_disks;

    bool m_scanning = false;
    bool m_cleaning = false;
    bool m_working = false; // cleaning or applying a setting
    std::string m_current = "overview";
    double m_sidebarWidth = 228;
    int m_generation = 0;
    bool m_scanWhenProgressCloses = false;

    std::shared_ptr<std::atomic_bool> m_alive;
    cutefish::base::Job m_scanJob;
    std::shared_ptr<std::atomic_bool> m_scanCancel;
    cutefish::base::Job m_cleanJob;
    std::shared_ptr<std::atomic_bool> m_cleanCancel;
    cutefish::base::Job m_settingJob;
    std::string m_iconPath;
};

int runApp(int argc, char** argv);

} // namespace views
