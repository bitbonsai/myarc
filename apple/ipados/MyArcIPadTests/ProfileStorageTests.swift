import MyArcCoreFFI
@testable import MyArcStorage
import WebKit
import XCTest

private enum TestWriteError: Error {
    case fail
}

@MainActor
final class ProfileStorageTests: XCTestCase {
    private func makeRoot() -> URL {
        FileManager.default.temporaryDirectory
            .appendingPathComponent("myarc-profile-tests-\(UUID().uuidString)", isDirectory: true)
    }

    private func cleanup(_ root: URL) {
        try? FileManager.default.removeItem(at: root)
    }

    func testFirstLaunchPersistsDefaultProfileAndReloadsIdentically() throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        XCTAssertEqual(registry.profiles.count, 1)
        XCTAssertEqual(registry.activeSession.record.name, "Personal")
        XCTAssertTrue(registry.activeSession.record.isDefault)
        XCTAssertEqual(registry.activeProfileID, registry.profiles[0].id)

        let manifestURL = root.appendingPathComponent("profiles-v1.json")
        XCTAssertTrue(FileManager.default.fileExists(atPath: manifestURL.path))
        let decoded = try JSONDecoder().decode(
            ProfilesManifest.self, from: Data(contentsOf: manifestURL))
        XCTAssertEqual(decoded.profiles, registry.profiles)
        XCTAssertEqual(decoded.activeProfileID, registry.activeProfileID)

        let reloaded = try ProfileRegistry(rootURL: root)
        XCTAssertEqual(reloaded.profiles, registry.profiles)
        XCTAssertEqual(reloaded.activeProfileID, registry.activeProfileID)
        XCTAssertEqual(
            try reloaded.activeSession.workspace.encodeJSON(),
            try registry.activeSession.workspace.encodeJSON())
    }

    func testSecondProfileGetsDistinctIdentityAndWebsiteDataStore() throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let personal = registry.activeSession
        let work = try registry.createProfile(name: "  Work  ")
        XCTAssertEqual(work.record.name, "Work")
        XCTAssertFalse(work.record.isDefault)
        XCTAssertNotEqual(work.id, personal.id)
        XCTAssertEqual(personal.websiteDataStore.identifier, personal.id)
        XCTAssertEqual(work.websiteDataStore.identifier, work.id)
        XCTAssertNotEqual(
            personal.websiteDataStore.identifier, work.websiteDataStore.identifier)

        XCTAssertThrowsError(try registry.createProfile(name: "   ")) { error in
            XCTAssertEqual(error as? ProfileStoreError, .invalidProfileName)
        }
        let tooLong = String(repeating: "a", count: 65)
        XCTAssertThrowsError(try registry.createProfile(name: tooLong)) { error in
            XCTAssertEqual(error as? ProfileStoreError, .invalidProfileName)
        }
    }

    func testWorkMutationsPersistToItsDirectoryOnly() throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let personal = registry.activeSession
        let work = try registry.createProfile(name: "Work")
        _ = try work.workspace.createSpace(name: "Work Space")
        let profileId = try work.workspace.sidebarSnapshot(windowId: 1).currentSpace.profileId
        let favorite = try work.workspace.addTemporaryItem(spaceId: 1)
        try work.workspace.setPlacement(
            itemId: favorite, placement: .favorite(profileId: profileId),
            canonicalUrl: "https://example.org/")
        try work.refreshSnapshot()
        XCTAssertEqual(work.sidebarSnapshot.favorites.map(\.id), [favorite])
        try work.persistWorkspace()

        let workFile = work.directoryURL.appendingPathComponent("myarc-workspace-v1.json")
        let expectedWorkFile = root
            .appendingPathComponent("profiles", isDirectory: true)
            .appendingPathComponent(work.id.uuidString.lowercased(), isDirectory: true)
            .appendingPathComponent("myarc-workspace-v1.json")
        XCTAssertEqual(workFile.standardizedFileURL.path, expectedWorkFile.standardizedFileURL.path)
        XCTAssertTrue(FileManager.default.fileExists(atPath: workFile.path))
        let saved = try WorkspaceEngine(json: String(contentsOf: workFile, encoding: .utf8))
        let savedSnapshot = try saved.sidebarSnapshot(windowId: 1)
        XCTAssertTrue(savedSnapshot.spaces.contains(where: { $0.name == "Work Space" }))
        XCTAssertEqual(savedSnapshot.favorites.map(\.id), [favorite])

        XCTAssertFalse(personal.sidebarSnapshot.spaces.contains(where: { $0.name == "Work Space" }))
        XCTAssertTrue(personal.sidebarSnapshot.favorites.isEmpty)
        let personalFile = personal.directoryURL.appendingPathComponent("myarc-workspace-v1.json")
        XCTAssertEqual(
            personalFile.standardizedFileURL.path,
            root.appendingPathComponent("myarc-workspace-v1.json").standardizedFileURL.path)
        XCTAssertFalse(FileManager.default.fileExists(atPath: personalFile.path))
    }

    func testDeleteProfileRemovesDirectoryAndLastProfileThrows() async throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let personalID = registry.activeProfileID
        let work = try registry.createProfile(name: "Work")
        _ = try registry.switchProfile(to: work.id)
        try work.persistWorkspace()
        let workDirectory = work.directoryURL
        XCTAssertTrue(FileManager.default.fileExists(atPath: workDirectory.path))

        try await registry.deleteProfile(work.id)
        let storeIDs = await WKWebsiteDataStore.allDataStoreIdentifiers
        XCTAssertFalse(storeIDs.contains(work.id))
        XCTAssertFalse(FileManager.default.fileExists(atPath: workDirectory.path))
        XCTAssertEqual(registry.profiles.map(\.id), [personalID])
        XCTAssertEqual(registry.activeProfileID, personalID)
        XCTAssertFalse(registry.profiles.contains(where: { $0.id == work.id }))

        XCTAssertThrowsError(try work.persistWorkspace()) { error in
            XCTAssertEqual(error as? ProfileStoreError, .sessionRetired)
        }
        XCTAssertFalse(FileManager.default.fileExists(atPath: workDirectory.path))

        do {
            try await registry.deleteProfile(personalID)
            XCTFail("Deleting the last Profile must throw.")
        } catch let error as ProfileStoreError {
            XCTAssertEqual(error, .cannotDeleteLastProfile)
        }
    }

    func testCorruptWorkspaceRestoresBackupAndSurvivesTwoReopens() throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let personal = registry.activeSession
        let durableSpace = try personal.workspace.createSpace(name: "Durable")
        try personal.persistWorkspace()
        _ = try personal.workspace.addPinUrl(
            spaceId: durableSpace, url: "https://example.org/", title: "Saved")
        try personal.persistWorkspace()

        let workspaceFile = personal.workspaceURL
        let backup = AtomicFileStore.backupURL(for: workspaceFile)
        XCTAssertTrue(FileManager.default.fileExists(atPath: backup.path))
        let backupBytes = try Data(contentsOf: backup)
        let corruptBytes = Data("{\"version\":1,\"broken".utf8)
        try corruptBytes.write(to: workspaceFile)

        let first = try ProfileRegistry(rootURL: root)
        let firstSnapshot = try first.activeSession.workspace.sidebarSnapshot(windowId: 1)
        XCTAssertTrue(firstSnapshot.spaces.contains(where: { $0.name == "Durable" }))
        XCTAssertTrue(firstSnapshot.spacePins.isEmpty)
        XCTAssertEqual(try Data(contentsOf: workspaceFile), backupBytes)

        let aside = AtomicFileStore.corruptURL(for: workspaceFile)
        XCTAssertTrue(FileManager.default.fileExists(atPath: aside.path))
        XCTAssertEqual(try Data(contentsOf: aside), corruptBytes)

        let second = try ProfileRegistry(rootURL: root)
        let secondSnapshot = try second.activeSession.workspace.sidebarSnapshot(windowId: 1)
        XCTAssertTrue(secondSnapshot.spaces.contains(where: { $0.name == "Durable" }))
        XCTAssertTrue(secondSnapshot.spacePins.isEmpty)
        XCTAssertEqual(try Data(contentsOf: workspaceFile), backupBytes)
    }

    func testCorruptManifestRestoresPrimaryAndKeepsProfileIdentity() throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let personalID = registry.activeProfileID
        try registry.renameProfile(personalID, to: "First")
        try registry.renameProfile(personalID, to: "Second")

        let manifestURL = registry.manifestURL
        let backup = AtomicFileStore.backupURL(for: manifestURL)
        XCTAssertTrue(FileManager.default.fileExists(atPath: backup.path))
        let backupBytes = try Data(contentsOf: backup)
        let corruptBytes = Data("{\"version\":1,\"broken".utf8)
        try corruptBytes.write(to: manifestURL)

        let first = try ProfileRegistry(rootURL: root)
        XCTAssertEqual(first.activeProfileID, personalID)
        XCTAssertEqual(first.profiles.map(\.id), [personalID])
        XCTAssertEqual(first.profiles.first?.name, "First")
        XCTAssertEqual(try Data(contentsOf: manifestURL), backupBytes)

        let aside = AtomicFileStore.corruptURL(for: manifestURL)
        XCTAssertTrue(FileManager.default.fileExists(atPath: aside.path))
        XCTAssertEqual(try Data(contentsOf: aside), corruptBytes)

        let second = try ProfileRegistry(rootURL: root)
        XCTAssertEqual(second.activeProfileID, personalID)
        XCTAssertEqual(second.profiles.map(\.id), [personalID])
        XCTAssertEqual(second.profiles.first?.name, "First")
    }

    func testInvalidManifestDefaultsNamesAndBackupCandidatesRejected() throws {
        let root = makeRoot()
        defer { cleanup(root) }
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)

        var duplicateDefault = ProfilesManifest(
            activeProfileID: UUID(),
            profiles: [
                ProfileRecord(id: UUID(), name: "Personal", isDefault: true, createdAtSecs: 1),
                ProfileRecord(id: UUID(), name: "Other", isDefault: true, createdAtSecs: 2),
            ])
        duplicateDefault.activeProfileID = duplicateDefault.profiles[0].id
        let manifestURL = root.appendingPathComponent("profiles-v1.json")
        try JSONEncoder().encode(duplicateDefault).write(to: manifestURL)
        XCTAssertThrowsError(try ProfileRegistry(rootURL: root)) { error in
            XCTAssertEqual(error as? ProfileStoreError, .invalidManifest)
        }

        let invalidName = ProfileRecord(
            id: UUID(), name: " Bad ", isDefault: true, createdAtSecs: 1)
        let badNameManifest = ProfilesManifest(
            activeProfileID: invalidName.id, profiles: [invalidName])
        try JSONEncoder().encode(badNameManifest).write(to: manifestURL)
        XCTAssertThrowsError(try ProfileRegistry(rootURL: root)) { error in
            XCTAssertEqual(error as? ProfileStoreError, .invalidManifest)
        }

        let corruptPrimary = Data("{\"version\":1".utf8)
        try corruptPrimary.write(to: manifestURL)
        try JSONEncoder().encode(duplicateDefault).write(
            to: AtomicFileStore.backupURL(for: manifestURL))
        XCTAssertThrowsError(try ProfileRegistry(rootURL: root))
        XCTAssertEqual(try Data(contentsOf: manifestURL), corruptPrimary)
    }

    func testFailedFinalManifestWriteResumesPendingDeletionAndRetiresSession() async throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let personalID = registry.activeProfileID
        let work = try registry.createProfile(name: "Work")
        _ = try registry.switchProfile(to: work.id)
        try work.persistWorkspace()
        let workDirectory = work.directoryURL

        registry.manifestWriteInterceptor = { manifest in
            if manifest.profiles.count == 1 {
                throw TestWriteError.fail
            }
        }
        do {
            try await registry.deleteProfile(work.id)
            XCTFail("The final manifest write should fail.")
        } catch {}

        XCTAssertFalse(FileManager.default.fileExists(atPath: workDirectory.path))
        XCTAssertEqual(registry.profiles.map(\.id), [personalID])
        XCTAssertEqual(registry.activeProfileID, personalID)

        let pendingDisk = try JSONDecoder().decode(
            ProfilesManifest.self, from: Data(contentsOf: registry.manifestURL))
        XCTAssertEqual(
            pendingDisk.pendingDeletions,
            [PendingProfileDeletion(id: work.id, isDefault: false)])
        XCTAssertTrue(pendingDisk.profiles.contains(where: { $0.id == work.id }))

        XCTAssertThrowsError(try work.persistWorkspace()) { error in
            XCTAssertEqual(error as? ProfileStoreError, .sessionRetired)
        }
        XCTAssertFalse(FileManager.default.fileExists(atPath: workDirectory.path))

        let recovered = try ProfileRegistry(rootURL: root)
        await recovered.resumePendingDeletions()
        XCTAssertEqual(recovered.profiles.map(\.id), [personalID])
        XCTAssertEqual(recovered.activeProfileID, personalID)
        XCTAssertFalse(FileManager.default.fileExists(atPath: workDirectory.path))
        let finalDisk = try JSONDecoder().decode(
            ProfilesManifest.self, from: Data(contentsOf: recovered.manifestURL))
        XCTAssertTrue(finalDisk.pendingDeletions.isEmpty)
        XCTAssertEqual(finalDisk.profiles.map(\.id), [personalID])
    }

    func testManifestCallbackReportsCommittedBytesAndSkipsFailedWrite() throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let work = try registry.createProfile(name: "Work")
        var events: [(manifest: ProfilesManifest, data: Data)] = []
        registry.onDidPersist = { manifest, data in
            events.append((manifest, data))
        }

        try registry.renameProfile(work.id, to: "Job")
        XCTAssertEqual(events.count, 1)
        XCTAssertEqual(events[0].manifest.profiles.first(where: { $0.id == work.id })?.name, "Job")
        let committedBytes = try Data(contentsOf: registry.manifestURL)
        XCTAssertEqual(events[0].data, committedBytes)
        XCTAssertEqual(
            try JSONDecoder().decode(ProfilesManifest.self, from: events[0].data),
            events[0].manifest)

        registry.manifestWriteInterceptor = { _ in
            throw TestWriteError.fail
        }
        XCTAssertThrowsError(try registry.renameProfile(work.id, to: "Failed"))
        XCTAssertEqual(events.count, 1)
        XCTAssertEqual(registry.profiles.first(where: { $0.id == work.id })?.name, "Job")
        XCTAssertEqual(try Data(contentsOf: registry.manifestURL), committedBytes)
    }

    func testConcurrentDeletesAreSerializedAndNeverEmptyRegistry() async throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let personalID = registry.activeProfileID
        let work = try registry.createProfile(name: "Work")
        let workID = work.id
        let workDirectory = work.directoryURL

        let first = Task { @MainActor in
            do {
                try await registry.deleteProfile(personalID)
                return nil as ProfileStoreError?
            } catch let error as ProfileStoreError {
                return error
            } catch {
                return ProfileStoreError.invalidManifest
            }
        }
        let second = Task { @MainActor in
            do {
                try await registry.deleteProfile(workID)
                return nil as ProfileStoreError?
            } catch let error as ProfileStoreError {
                return error
            } catch {
                return ProfileStoreError.invalidManifest
            }
        }
        let firstError = await first.value
        let secondError = await second.value
        XCTAssertEqual(
            [firstError, secondError].compactMap { $0 }, [.cannotDeleteLastProfile])
        XCTAssertEqual(registry.profiles.count, 1)
        let remainingID = registry.profiles[0].id
        XCTAssertEqual(registry.activeSession.id, remainingID)
        if remainingID == personalID {
            XCTAssertFalse(FileManager.default.fileExists(atPath: workDirectory.path))
        } else {
            XCTAssertFalse(
                FileManager.default.fileExists(
                    atPath: root.appendingPathComponent("myarc-workspace-v1.json").path))
        }
    }

    func testSessionKeepsResolvedWindowWhenOnlyWindowTwoSurvives() throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let session = registry.activeSession
        let secondWindow = try session.workspace.createWindow(spaceId: 1)
        XCTAssertEqual(secondWindow, 2)
        try session.workspace.closeWindow(windowId: 1)
        try session.persistWorkspace()

        let reopened = try ProfileRegistry(rootURL: root)
        let restored = reopened.activeSession
        XCTAssertEqual(restored.windowId, 2)
        try restored.refreshSnapshot()
        XCTAssertEqual(restored.sidebarSnapshot.windowId, 2)
    }

    func testPausedDeletionPreservesConcurrentCreateRenameAndSwitch() async throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let registry = try ProfileRegistry(rootURL: root)
        let personalID = registry.activeProfileID
        let work = try registry.createProfile(name: "Work")
        let workID = work.id
        let workDirectory = work.directoryURL
        _ = try registry.switchProfile(to: workID)
        try work.persistWorkspace()

        var removalStarted = false
        var startWaiters: [CheckedContinuation<Void, Never>] = []
        var resumeRemoval: CheckedContinuation<Void, Never>?
        registry.profileStoreRemover = { id in
            XCTAssertEqual(id, workID)
            removalStarted = true
            let waiters = startWaiters
            startWaiters.removeAll()
            for waiter in waiters {
                waiter.resume()
            }
            await withCheckedContinuation { continuation in
                resumeRemoval = continuation
            }
        }

        let deleteTask = Task { @MainActor in
            do {
                try await registry.deleteProfile(workID)
                return nil as ProfileStoreError?
            } catch let error as ProfileStoreError {
                return error
            } catch {
                return ProfileStoreError.invalidManifest
            }
        }
        if !removalStarted {
            await withCheckedContinuation { continuation in
                if removalStarted {
                    continuation.resume()
                } else {
                    startWaiters.append(continuation)
                }
            }
        }
        XCTAssertTrue(removalStarted)
        XCTAssertEqual(registry.activeProfileID, personalID)

        XCTAssertThrowsError(try registry.session(for: workID)) { error in
            XCTAssertEqual(error as? ProfileStoreError, .profilePendingDeletion(workID))
        }
        XCTAssertThrowsError(try registry.renameProfile(workID, to: "Nope")) { error in
            XCTAssertEqual(error as? ProfileStoreError, .profilePendingDeletion(workID))
        }
        XCTAssertThrowsError(try registry.switchProfile(to: workID)) { error in
            XCTAssertEqual(error as? ProfileStoreError, .profilePendingDeletion(workID))
        }

        let extra = try registry.createProfile(name: "Extra")
        try registry.renameProfile(personalID, to: "Home")
        _ = try registry.switchProfile(to: extra.id)
        XCTAssertEqual(registry.activeProfileID, extra.id)

        guard let continuation = resumeRemoval else {
            XCTFail("The deletion remover was not suspended.")
            return
        }
        resumeRemoval = nil
        continuation.resume()
        let deleteError = await deleteTask.value
        XCTAssertNil(deleteError)

        XCTAssertFalse(FileManager.default.fileExists(atPath: workDirectory.path))
        XCTAssertEqual(registry.profiles.map(\.id), [personalID, extra.id])
        XCTAssertEqual(registry.profiles.first(where: { $0.id == personalID })?.name, "Home")
        XCTAssertEqual(registry.activeProfileID, extra.id)
        XCTAssertEqual(registry.activeSession.id, extra.id)

        let disk = try JSONDecoder().decode(
            ProfilesManifest.self, from: Data(contentsOf: registry.manifestURL))
        XCTAssertEqual(disk.profiles.map(\.id), [personalID, extra.id])
        XCTAssertEqual(disk.profiles.first(where: { $0.id == personalID })?.name, "Home")
        XCTAssertEqual(disk.activeProfileID, extra.id)
        XCTAssertTrue(disk.pendingDeletions.isEmpty)
    }

    func testFailedRemovalKeepsPendingAndProtectsLastUsableProfileOnRestart() async throws {
        let root = makeRoot()
        defer { cleanup(root) }

        let personalID: UUID
        let workID: UUID
        let workDirectory: URL
        do {
            let registry = try ProfileRegistry(rootURL: root)
            personalID = registry.activeProfileID
            let work = try registry.createProfile(name: "Work")
            workID = work.id
            workDirectory = work.directoryURL
            _ = try registry.switchProfile(to: workID)
            try work.persistWorkspace()
            registry.profileStoreRemover = { _ in
                throw TestWriteError.fail
            }

            do {
                try await registry.deleteProfile(workID)
                XCTFail("Store removal should fail.")
            } catch {}

            XCTAssertEqual(registry.activeProfileID, personalID)
            XCTAssertTrue(FileManager.default.fileExists(atPath: workDirectory.path))
            XCTAssertThrowsError(try registry.session(for: workID)) { error in
                XCTAssertEqual(error as? ProfileStoreError, .profilePendingDeletion(workID))
            }
            XCTAssertThrowsError(try registry.renameProfile(workID, to: "Nope")) { error in
                XCTAssertEqual(error as? ProfileStoreError, .profilePendingDeletion(workID))
            }
            XCTAssertThrowsError(try registry.switchProfile(to: workID)) { error in
                XCTAssertEqual(error as? ProfileStoreError, .profilePendingDeletion(workID))
            }
            XCTAssertThrowsError(try work.persistWorkspace()) { error in
                XCTAssertEqual(error as? ProfileStoreError, .sessionRetired)
            }
            do {
                try await registry.deleteProfile(workID)
                XCTFail("A pending Profile cannot be deleted again.")
            } catch let error as ProfileStoreError {
                XCTAssertEqual(error, .profilePendingDeletion(workID))
            }
            do {
                try await registry.deleteProfile(personalID)
                XCTFail("The last usable Profile cannot be deleted.")
            } catch let error as ProfileStoreError {
                XCTAssertEqual(error, .cannotDeleteLastProfile)
            }
            XCTAssertEqual(registry.activeSession.id, personalID)

            let pendingDisk = try JSONDecoder().decode(
                ProfilesManifest.self, from: Data(contentsOf: registry.manifestURL))
            XCTAssertEqual(
                pendingDisk.pendingDeletions,
                [PendingProfileDeletion(id: workID, isDefault: false)])
            XCTAssertTrue(pendingDisk.profiles.contains(where: { $0.id == workID }))
            XCTAssertEqual(pendingDisk.activeProfileID, personalID)
        }

        let recovered = try ProfileRegistry(rootURL: root)
        let defaultRemover = recovered.profileStoreRemover
        recovered.profileStoreRemover = { _ in
            throw TestWriteError.fail
        }
        await recovered.resumePendingDeletions()

        let stillPendingDisk = try JSONDecoder().decode(
            ProfilesManifest.self, from: Data(contentsOf: recovered.manifestURL))
        XCTAssertEqual(
            stillPendingDisk.pendingDeletions,
            [PendingProfileDeletion(id: workID, isDefault: false)])
        XCTAssertTrue(FileManager.default.fileExists(atPath: workDirectory.path))
        XCTAssertTrue(recovered.profiles.contains(where: { $0.id == workID }))
        XCTAssertThrowsError(try recovered.session(for: workID)) { error in
            XCTAssertEqual(error as? ProfileStoreError, .profilePendingDeletion(workID))
        }
        do {
            try await recovered.deleteProfile(personalID)
            XCTFail("The last usable Profile cannot be deleted after restart.")
        } catch let error as ProfileStoreError {
            XCTAssertEqual(error, .cannotDeleteLastProfile)
        }

        recovered.profileStoreRemover = defaultRemover
        await recovered.resumePendingDeletions()

        XCTAssertFalse(FileManager.default.fileExists(atPath: workDirectory.path))
        XCTAssertEqual(recovered.profiles.map(\.id), [personalID])
        XCTAssertEqual(recovered.activeProfileID, personalID)
        let finalDisk = try JSONDecoder().decode(
            ProfilesManifest.self, from: Data(contentsOf: recovered.manifestURL))
        XCTAssertTrue(finalDisk.pendingDeletions.isEmpty)
        XCTAssertEqual(finalDisk.profiles.map(\.id), [personalID])
        XCTAssertEqual(finalDisk.activeProfileID, personalID)
    }
}
