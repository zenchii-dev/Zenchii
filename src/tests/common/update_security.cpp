// SPDX-FileCopyrightText: Copyright 2026 Zenchii Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#include "frontend_common/update/archive.h"
#include "frontend_common/update/crypto.h"
#include "frontend_common/update/install_state.h"
#include "frontend_common/update/journal.h"
#include "frontend_common/update/lock.h"
#include "frontend_common/update/manifest.h"
#include "frontend_common/update_installer.h"

namespace fs = std::filesystem;

namespace {

struct TempDir {
    fs::path path;
    TempDir() {
        std::mt19937_64 rng{std::random_device{}()};
        for (int i = 0; i < 100; ++i) {
            auto p = fs::temp_directory_path() / ("zenchii-upd-sec-" + std::to_string(rng()));
            std::error_code ec;
            if (fs::create_directories(p, ec)) { path = p; return; }
        }
        path = fs::temp_directory_path() / "zenchii-upd-sec-fallback";
        fs::create_directories(path);
    }
    ~TempDir() { std::error_code ec; fs::remove_all(path, ec); }
};

std::string Sha256Hex(std::string_view data) {
    auto d = UpdateCrypto::Sha256(std::span<const u8>(reinterpret_cast<const u8*>(data.data()), data.size()));
    REQUIRE(d);
    return UpdateCrypto::ToHex(*d);
}

void Write(const fs::path& p, std::string_view data) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
}

std::string Read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

UpdateInstaller::InstallOptions MkOpts(const std::vector<std::pair<std::string, std::string>>& files) {
    UpdateInstaller::InstallOptions o;
    o.transaction_id = "txn-test";
    o.target_version = "0.2.0";
    o.previous_version = "0.1.0";
    o.channel = "stable";
    o.require_expected_hashes = true;
    o.allow_unexpected_files = false;
    for (auto& [p, c] : files) {
        o.expected_file_hashes.emplace_back(p, Sha256Hex(c));
        o.expected_file_sizes.emplace_back(p, static_cast<u64>(c.size()));
    }
    return o;
}

class FaultHookGuard {
public:
    FaultHookGuard(UpdateInstaller::FaultHook hook, void* ctx = nullptr) {
        UpdateInstaller::SetFaultHook(hook, ctx);
    }
    FaultHookGuard(const FaultHookGuard&) = delete;
    FaultHookGuard& operator=(const FaultHookGuard&) = delete;
    ~FaultHookGuard() {
        UpdateInstaller::SetFaultHook(nullptr, nullptr);
    }
};

std::string JournalState(const fs::path& install) {
    auto j = UpdateInstaller::LoadJournal(UpdateInstallState::JournalPath(install));
    return j ? j->state : std::string{};
}

void SetJournalState(const fs::path& install, std::string_view state) {
    const auto path = UpdateInstallState::JournalPath(install);
    auto j = UpdateInstaller::LoadJournal(path);
    REQUIRE(j.has_value());
    j->state = std::string(state);
    REQUIRE(UpdateInstaller::SaveJournal(path, *j));
}

void PrepareAwaitingInstall(const fs::path& staging, const fs::path& install) {
    fs::create_directories(staging);
    fs::create_directories(install);
    Write(install / "Zenchii.exe", "old");
    Write(install / "user" / "save.bin", "SAVE");
    Write(staging / "Zenchii.exe", "new");
    auto opts = MkOpts({{"Zenchii.exe", "new"}});
    opts.transaction_id = "txn-recovery";
    REQUIRE(UpdateInstaller::InstallTransactional(staging, install, opts).success);
    CHECK(JournalState(install) == "AwaitingHealthCheck");
}

} // namespace

TEST_CASE("Transactional install rejects unexpected staged file", "[update][install][security]") {
    TempDir td;
    const auto staging = td.path / "staging";
    const auto install = td.path / "install";
    fs::create_directories(staging); fs::create_directories(install);
    Write(staging / "Zenchii.exe", "new");
    Write(staging / "evil.dll", "bad");
    auto opts = MkOpts({{"Zenchii.exe", "new"}});
    auto r = UpdateInstaller::InstallTransactional(staging, install, opts);
    CHECK_FALSE(r.success);
}

TEST_CASE("Transactional install rejects missing required staged file", "[update][install][security]") {
    TempDir td;
    const auto staging = td.path / "staging";
    const auto install = td.path / "install";
    fs::create_directories(staging); fs::create_directories(install);
    Write(staging / "Zenchii.exe", "new");
    auto opts = MkOpts({{"Zenchii.exe", "new"}, {"Qt6Core.dll", "qt"}});
    auto r = UpdateInstaller::InstallTransactional(staging, install, opts);
    CHECK_FALSE(r.success);
}

TEST_CASE("Transactional install rejects hash mismatch", "[update][install][security]") {
    TempDir td;
    const auto staging = td.path / "staging";
    const auto install = td.path / "install";
    fs::create_directories(staging); fs::create_directories(install);
    Write(staging / "Zenchii.exe", "tampered");
    auto opts = MkOpts({{"Zenchii.exe", "expected"}});
    auto r = UpdateInstaller::InstallTransactional(staging, install, opts);
    CHECK_FALSE(r.success);
}

TEST_CASE("Transactional install preserves user data and is health-ack gated", "[update][install][data]") {
    TempDir td;
    const auto staging = td.path / "staging";
    const auto install = td.path / "install";
    fs::create_directories(staging); fs::create_directories(install);
    Write(install / "Zenchii.exe", "old");
    Write(install / "user" / "save.bin", "SAVE");
    Write(staging / "Zenchii.exe", "new");
    auto opts = MkOpts({{"Zenchii.exe", "new"}});
    auto r = UpdateInstaller::InstallTransactional(staging, install, opts);
    REQUIRE(r.success);
    CHECK(Read(install / "Zenchii.exe") == "new");
    CHECK(Read(install / "user" / "save.bin") == "SAVE");

    // No health ack -> recovery should rollback
    auto rec = UpdateInstaller::RecoverPending(install);
    REQUIRE(rec.success);
    CHECK(Read(install / "Zenchii.exe") == "old");
    CHECK(Read(install / "user" / "save.bin") == "SAVE");
}

TEST_CASE("Health ack commits update and cleanup", "[update][install][recovery]") {
    TempDir td;
    const auto staging = td.path / "staging";
    const auto install = td.path / "install";
    fs::create_directories(staging); fs::create_directories(install);
    Write(install / "Zenchii.exe", "old");
    Write(staging / "Zenchii.exe", "new");
    auto opts = MkOpts({{"Zenchii.exe", "new"}});
    opts.transaction_id = "txn-commit";
    opts.target_version = "0.2.0";
    REQUIRE(UpdateInstaller::InstallTransactional(staging, install, opts).success);
    REQUIRE(UpdateInstaller::WriteHealthAck(install, "txn-commit", "0.2.0"));
    auto rec = UpdateInstaller::RecoverPending(install);
    REQUIRE(rec.success);
    CHECK(Read(install / "Zenchii.exe") == "new");
}
TEST_CASE("Fault injection: install recovers idempotently at boundaries", "[update][install][recovery][fault]") {
    const char* faults[] = {
        "before_journal_create", "after_journal_create", "before_backup", "after_backup",
        "before_file_replace", "after_file_replace", "before_health_ack"
    };
    const fs::path manifest_name{std::string(UpdateInstaller::ManifestName)};
    for (const char* fault : faults) {
        TempDir td;
        const auto staging = td.path / "staging";
        const auto install = td.path / "install";
        fs::create_directories(staging);
        fs::create_directories(install);
        Write(install / "Zenchii.exe", "old-exe");
        Write(install / "Qt6Core.dll", "old-qt");
        Write(install / "obsolete.txt", "old-obsolete");
        Write(install / "user" / "save.bin", "SAVE");
        Write(install / manifest_name, "Zenchii.exe\nQt6Core.dll\nobsolete.txt\n");
        Write(staging / "Zenchii.exe", "new-exe");
        Write(staging / "Qt6Core.dll", "new-qt");
        auto opts = MkOpts({{"Zenchii.exe", "new-exe"}, {"Qt6Core.dll", "new-qt"}});
        opts.transaction_id = std::string("txn-") + fault;
        {
            FaultHookGuard guard([](std::string_view point, void* ctx) -> bool {
                return point == *static_cast<const char**>(ctx);
            }, const_cast<char**>(&fault));
            auto r = UpdateInstaller::InstallTransactional(staging, install, opts);
            INFO("fault=" << fault << " error=" << static_cast<int>(r.error) << " message=" << r.message);
        }
        // Fault may cause failure or early return; repeated recovery must converge safely.
        for (int i = 0; i < 3; ++i) {
            auto rec = UpdateInstaller::RecoverPending(install);
            CHECK((rec.success || rec.error == UpdateInstaller::InstallError::RecoveryRequired));
        }
        CHECK(Read(install / "user" / "save.bin") == "SAVE");
        INFO("fault=" << fault
                      << " exe=" << Read(install / "Zenchii.exe")
                      << " qt=" << Read(install / "Qt6Core.dll")
                      << " obsolete_exists=" << fs::exists(install / "obsolete.txt"));
        const bool all_old = Read(install / "Zenchii.exe") == "old-exe" &&
                             Read(install / "Qt6Core.dll") == "old-qt" &&
                             Read(install / "obsolete.txt") == "old-obsolete";
        const bool all_new = Read(install / "Zenchii.exe") == "new-exe" &&
                             Read(install / "Qt6Core.dll") == "new-qt" &&
                             !fs::exists(install / "obsolete.txt");
        CHECK((all_old || all_new));
        // No health ack is written in this matrix, so the coherent result must be the old version.
        CHECK(all_old);
        const auto state = JournalState(install);
        CHECK((state.empty() || state == "RolledBack" || state == "RecoveryRequired"));
    }
}

TEST_CASE("Corrupt journal requires recovery and does not damage user data", "[update][install][recovery]") {
    TempDir td;
    const auto install = td.path / "install";
    fs::create_directories(install);
    Write(install / "user" / "save.bin", "SAVE");
    const auto jp = UpdateInstallState::JournalPath(install);
    fs::create_directories(jp.parent_path());
    Write(jp, "{not json");
    auto rec = UpdateInstaller::RecoverPending(install);
    CHECK_FALSE(rec.success);
    CHECK(rec.error == UpdateInstaller::InstallError::JournalError);
    CHECK(Read(install / "user" / "save.bin") == "SAVE");
}
TEST_CASE("Recovery rejects corrupted backup and preserves last known-good state", "[update][recovery][integrity]") {
    TempDir td;
    const auto staging = td.path / "staging";
    const auto install = td.path / "install";
    fs::create_directories(staging); fs::create_directories(install);
    Write(install / "Zenchii.exe", "old");
    Write(install / "user" / "save.bin", "SAVE");
    Write(staging / "Zenchii.exe", "new");
    auto opts = MkOpts({{"Zenchii.exe", "new"}});
    opts.transaction_id = "txn-corrupt-backup";
    REQUIRE(UpdateInstaller::InstallTransactional(staging, install, opts).success);
    // Corrupt backup
    auto jp = UpdateInstallState::JournalPath(install);
    auto j = UpdateInstaller::LoadJournal(jp);
    REQUIRE(j);
    Write(fs::path(j->backup_dir) / "Zenchii.exe", "corrupt");
    auto rec = UpdateInstaller::RecoverPending(install);
    CHECK_FALSE(rec.success);
    CHECK(rec.error == UpdateInstaller::InstallError::RecoveryRequired);
    CHECK(Read(install / "user" / "save.bin") == "SAVE");
}

TEST_CASE("Recovery handles missing backup files", "[update][recovery][integrity]") {
    TempDir td;
    const auto staging = td.path / "staging";
    const auto install = td.path / "install";
    fs::create_directories(staging); fs::create_directories(install);
    Write(install / "Zenchii.exe", "old");
    Write(install / "user" / "save.bin", "SAVE");
    Write(staging / "Zenchii.exe", "new");
    auto opts = MkOpts({{"Zenchii.exe", "new"}});
    opts.transaction_id = "txn-missing-backup";
    REQUIRE(UpdateInstaller::InstallTransactional(staging, install, opts).success);
    auto jp = UpdateInstallState::JournalPath(install);
    auto j = UpdateInstaller::LoadJournal(jp);
    REQUIRE(j);
    std::error_code ec; fs::remove(fs::path(j->backup_dir) / "Zenchii.exe", ec);
    auto rec = UpdateInstaller::RecoverPending(install);
    CHECK_FALSE(rec.success);
    CHECK(Read(install / "user" / "save.bin") == "SAVE");
}

TEST_CASE("Recovery is idempotent for committed/rolledback states", "[update][recovery]") {
    TempDir td;
    const auto install = td.path / "install";
    fs::create_directories(install);
    Write(install / "Zenchii.exe", "ok");
    // no journal
    for (int i = 0; i < 3; ++i) {
        auto r = UpdateInstaller::RecoverPending(install);
        CHECK(r.success);
    }
}

TEST_CASE("Contradictory/corrupt journal is rejected safely", "[update][recovery][security]") {
    TempDir td;
    const auto install = td.path / "install";
    fs::create_directories(install);
    Write(install / "user" / "save.bin", "SAVE");
    const auto jp = UpdateInstallState::JournalPath(install);
    fs::create_directories(jp.parent_path());
    // Contradictory: committed but missing fields / wrong schema
    Write(jp, "{\"schema_version\":999,\"state\":\"Committed\",\"transaction_id\":\"x\"}");
    auto rec = UpdateInstaller::RecoverPending(install);
    // Either rejected as journal error or handled safely; must not damage user data
    CHECK(Read(install / "user" / "save.bin") == "SAVE");
    // incomplete garbage
    Write(jp, "{");
    auto rec2 = UpdateInstaller::RecoverPending(install);
    CHECK_FALSE(rec2.success);
    CHECK(Read(install / "user" / "save.bin") == "SAVE");
}

TEST_CASE("Health ack must match transaction and version before commit", "[update][recovery][health][security]") {
    TempDir td;
    const auto staging = td.path / "staging";
    const auto install = td.path / "install";
    const auto ack_path = UpdateInstallState::HealthAckPath(install);
    const auto ack_tmp = fs::path{ack_path.string() + ".tmp"};

    SECTION("wrong transaction id") {
        PrepareAwaitingInstall(staging, install);
        REQUIRE(UpdateInstaller::WriteHealthAck(install, "other-txn", "0.2.0"));
    }
    SECTION("wrong version") {
        PrepareAwaitingInstall(staging, install);
        REQUIRE(UpdateInstaller::WriteHealthAck(install, "txn-recovery", "9.9.9"));
    }
    SECTION("malformed ack json") {
        PrepareAwaitingInstall(staging, install);
        Write(ack_path, "{not json");
    }
    SECTION("temporary ack file only") {
        PrepareAwaitingInstall(staging, install);
        Write(ack_tmp, "{\"transaction_id\":\"txn-recovery\",\"version\":\"0.2.0\"}");
        CHECK_FALSE(fs::exists(ack_path));
    }

    auto recovered = UpdateInstaller::RecoverPending(install);
    INFO("health ack recovery error=" << static_cast<int>(recovered.error) << " message=" << recovered.message);
    REQUIRE(recovered.success);
    CHECK(Read(install / "Zenchii.exe") == "old");
    CHECK(Read(install / "user" / "save.bin") == "SAVE");
    CHECK(JournalState(install) == "RolledBack");
}

TEST_CASE("RecoverPending converges from non-terminal journal states", "[update][recovery][journal]") {
    const char* states[] = {"Validating", "Prepared", "BackupCreated", "Applying", "FilesApplied",
                            "RollingBack", "RecoveryRequired", "Failed", "AwaitingHealthCheck"};
    for (const char* state : states) {
        TempDir td;
        const auto staging = td.path / "staging";
        const auto install = td.path / "install";
        PrepareAwaitingInstall(staging, install);
        SetJournalState(install, state);

        auto recovered = UpdateInstaller::RecoverPending(install);
        INFO("journal state=" << state << " error=" << static_cast<int>(recovered.error));
        REQUIRE(recovered.success);
        CHECK(Read(install / "Zenchii.exe") == "old");
        CHECK(Read(install / "user" / "save.bin") == "SAVE");
        CHECK(JournalState(install) == "RolledBack");

        for (int i = 0; i < 3; ++i) {
            auto again = UpdateInstaller::RecoverPending(install);
            CHECK(again.success);
            CHECK(Read(install / "Zenchii.exe") == "old");
            CHECK(JournalState(install) == "RolledBack");
        }
    }
}

TEST_CASE("RecoverPending leaves terminal journal states untouched", "[update][recovery][journal]") {
    const char* states[] = {"Committed", "RolledBack", "Idle"};
    for (const char* state : states) {
        TempDir td;
        const auto staging = td.path / "staging";
        const auto install = td.path / "install";
        PrepareAwaitingInstall(staging, install);
        SetJournalState(install, state);

        auto recovered = UpdateInstaller::RecoverPending(install);
        INFO("journal state=" << state << " error=" << static_cast<int>(recovered.error));
        REQUIRE(recovered.success);
        CHECK(Read(install / "Zenchii.exe") == "new");
        CHECK(Read(install / "user" / "save.bin") == "SAVE");
        CHECK(JournalState(install) == std::string(state));
    }
}

TEST_CASE("Transactional install refuses to start during an incomplete transaction", "[update][install][recovery]") {
    TempDir td;
    const auto staging = td.path / "staging";
    const auto staging2 = td.path / "staging2";
    const auto install = td.path / "install";
    fs::create_directories(staging);
    fs::create_directories(staging2);
    fs::create_directories(install);
    Write(install / "Zenchii.exe", "old");
    Write(install / "user" / "save.bin", "SAVE");
    Write(staging / "Zenchii.exe", "new");
    auto opts = MkOpts({{"Zenchii.exe", "new"}});
    opts.transaction_id = "txn-first";
    REQUIRE(UpdateInstaller::InstallTransactional(staging, install, opts).success);

    Write(staging2 / "Zenchii.exe", "newer");
    auto opts2 = MkOpts({{"Zenchii.exe", "newer"}});
    opts2.transaction_id = "txn-second";
    auto blocked = UpdateInstaller::InstallTransactional(staging2, install, opts2);
    CHECK_FALSE(blocked.success);
    CHECK(blocked.error == UpdateInstaller::InstallError::RecoveryRequired);
    CHECK(Read(install / "Zenchii.exe") == "new");
    CHECK(Read(install / "user" / "save.bin") == "SAVE");
    CHECK(JournalState(install) == "AwaitingHealthCheck");
}

TEST_CASE("Update lock is reentrant and released", "[update][install][lock]") {
    TempDir td;
    const auto install = td.path / "install";
    fs::create_directories(install);
    std::string error;

    auto first = UpdateInstaller::AcquireUpdateLock(install, &error);
    REQUIRE(first.locked);
    auto second = UpdateInstaller::AcquireUpdateLock(install, &error);
    CHECK(second.locked);
    CHECK_FALSE(second.owns_file_lock);

    UpdateInstaller::ReleaseUpdateLock(second);
    auto third = UpdateInstaller::AcquireUpdateLock(install, &error);
    CHECK(third.locked);
    CHECK_FALSE(third.owns_file_lock);

    UpdateInstaller::ReleaseUpdateLock(first);
    UpdateInstaller::ReleaseUpdateLock(third);
    auto fourth = UpdateInstaller::AcquireUpdateLock(install, &error);
    REQUIRE(fourth.locked);
#ifdef _WIN32
    CHECK(fourth.owns_file_lock);
#endif
    UpdateInstaller::ReleaseUpdateLock(fourth);
}

#ifdef _WIN32
TEST_CASE("Transactional install fails while another OS handle holds the lock", "[update][install][lock][security]") {
    TempDir td;
    const auto staging = td.path / "staging";
    const auto install = td.path / "install";
    fs::create_directories(staging);
    fs::create_directories(install);
    Write(install / "Zenchii.exe", "old");
    Write(staging / "Zenchii.exe", "new");

    const auto state_dir = UpdateInstallState::StateDir(install);
    fs::create_directories(state_dir);
    UpdateInstaller::Lock holder{state_dir / "transaction.lock"};
    REQUIRE(holder.Held());
    std::string error;
    auto attempted = UpdateInstaller::AcquireUpdateLock(install, &error);
    CHECK_FALSE(attempted.locked);
    CHECK_FALSE(error.empty());

    auto opts = MkOpts({{"Zenchii.exe", "new"}});
    opts.transaction_id = "txn-held-lock";
    auto result = UpdateInstaller::InstallTransactional(staging, install, opts);
    CHECK_FALSE(result.success);
    CHECK(result.error == UpdateInstaller::InstallError::IoError);
    CHECK(Read(install / "Zenchii.exe") == "old");
    CHECK_FALSE(fs::exists(UpdateInstallState::JournalPath(install)));
}
#endif

TEST_CASE("Fault injection during commit leaves recovery idempotent", "[update][install][recovery][fault]") {
    TempDir td;
    const auto staging = td.path / "staging";
    const auto install = td.path / "install";
    PrepareAwaitingInstall(staging, install);
    REQUIRE(UpdateInstaller::WriteHealthAck(install, "txn-recovery", "0.2.0"));
    const auto j = UpdateInstaller::LoadJournal(UpdateInstallState::JournalPath(install));
    REQUIRE(j.has_value());
    const auto backup = fs::path(j->backup_dir);
    REQUIRE(fs::exists(backup));

    {
        FaultHookGuard guard([](std::string_view point, void*) { return point == "during_commit"; });
        auto interrupted = UpdateInstaller::RecoverPending(install);
        CHECK_FALSE(interrupted.success);
        CHECK(interrupted.error == UpdateInstaller::InstallError::Cancelled);
    }
    CHECK(Read(install / "Zenchii.exe") == "new");
    CHECK(Read(install / "user" / "save.bin") == "SAVE");
    CHECK(JournalState(install) == "AwaitingHealthCheck");
    CHECK(fs::exists(backup));
    CHECK(fs::exists(staging));

    auto recovered = UpdateInstaller::RecoverPending(install);
    REQUIRE(recovered.success);
    CHECK(Read(install / "Zenchii.exe") == "new");
    CHECK(Read(install / "user" / "save.bin") == "SAVE");
    CHECK(JournalState(install) == "Committed");
    CHECK_FALSE(fs::exists(staging));
    CHECK(fs::exists(backup));

    for (int i = 0; i < 3; ++i) {
        auto again = UpdateInstaller::RecoverPending(install);
        CHECK(again.success);
        CHECK(JournalState(install) == "Committed");
        CHECK(Read(install / "Zenchii.exe") == "new");
    }
}

TEST_CASE("Fault injection during rollback leaves recovery idempotent", "[update][install][recovery][fault]") {
    TempDir td;
    const auto staging = td.path / "staging";
    const auto install = td.path / "install";
    PrepareAwaitingInstall(staging, install);
    const auto j = UpdateInstaller::LoadJournal(UpdateInstallState::JournalPath(install));
    REQUIRE(j.has_value());
    const auto backup = fs::path(j->backup_dir);
    REQUIRE(fs::exists(backup));

    {
        FaultHookGuard guard([](std::string_view point, void*) { return point == "during_rollback"; });
        auto interrupted = UpdateInstaller::RecoverPending(install);
        CHECK_FALSE(interrupted.success);
        CHECK(interrupted.error == UpdateInstaller::InstallError::Cancelled);
    }
    CHECK(Read(install / "Zenchii.exe") == "new");
    CHECK(Read(install / "user" / "save.bin") == "SAVE");
    CHECK(JournalState(install) == "RollingBack");
    CHECK(fs::exists(backup));

    auto recovered = UpdateInstaller::RecoverPending(install);
    REQUIRE(recovered.success);
    CHECK(Read(install / "Zenchii.exe") == "old");
    CHECK(Read(install / "user" / "save.bin") == "SAVE");
    CHECK(JournalState(install) == "RolledBack");
    CHECK_FALSE(fs::exists(backup));

    for (int i = 0; i < 3; ++i) {
        auto again = UpdateInstaller::RecoverPending(install);
        CHECK(again.success);
        CHECK(JournalState(install) == "RolledBack");
        CHECK(Read(install / "Zenchii.exe") == "old");
    }
}
