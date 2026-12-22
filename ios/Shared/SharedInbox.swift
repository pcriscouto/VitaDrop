import Foundation

/// Files handed over by the Share extension. It only copies them here; the app
/// takes them into its queue the next time it is open. Each share is a folder,
/// named "….partial" until complete, so the app never sees half of one.
struct SharedInbox: Sendable {
    static let group = "group.com.pedrocouto.vitadrop"
    let root: URL

    init(root: URL) { self.root = root }
    init?() {
        guard let container = FileManager.default.containerURL(forSecurityApplicationGroupIdentifier: Self.group) else { return nil }
        root = container.appendingPathComponent("Inbox", isDirectory: true)
    }

    // MARK: Extension side

    func begin() throws -> URL {
        let folder = root.appendingPathComponent(UUID().uuidString + ".partial", isDirectory: true)
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        return folder
    }

    /// Takes the file under a name the Vita accepts; two files never collide.
    @discardableResult
    static func place(_ source: URL, named name: String, in folder: URL) throws -> URL {
        let safe = safeName(name) as NSString
        var target = folder.appendingPathComponent(safe as String), copy = 2
        while FileManager.default.fileExists(atPath: target.path) {
            let suffix = " (\(copy))" + (safe.pathExtension.isEmpty ? "" : "." + safe.pathExtension)
            target = folder.appendingPathComponent(shortened(safe.deletingPathExtension, to: 120 - suffix.utf8.count) + suffix)
            copy += 1
        }
        try FileManager.default.copyItem(at: source, to: target)
        return target
    }

    func commit(_ folder: URL) throws {
        try FileManager.default.moveItem(at: folder, to: folder.deletingPathExtension())
    }

    // MARK: App side

    /// Complete shares, oldest first. Leftovers of an interrupted one go away.
    func waiting(now: Date = .now) -> [URL] {
        let keys: Set<URLResourceKey> = [.contentModificationDateKey]
        let entries = (try? FileManager.default.contentsOfDirectory(at: root, includingPropertiesForKeys: Array(keys))) ?? []
        func date(_ url: URL) -> Date { (try? url.resourceValues(forKeys: keys))?.contentModificationDate ?? now }
        for old in entries where old.pathExtension == "partial" && now.timeIntervalSince(date(old)) > 86_400 { remove(old) }
        return entries.filter { UUID(uuidString: $0.lastPathComponent) != nil }.sorted { date($0) < date($1) }
    }

    func files(in entry: URL) throws -> [URL] {
        try FileManager.default.contentsOfDirectory(at: entry, includingPropertiesForKeys: nil)
            .sorted { $0.lastPathComponent < $1.lastPathComponent }
    }

    func remove(_ entry: URL) { try? FileManager.default.removeItem(at: entry) }

    // MARK: Names

    /// The rules of LocalFileImporter, applied instead of refused: whoever
    /// shares a file did not choose its name.
    static func safeName(_ name: String) -> String {
        let forbidden = "/\\:*?\"<>|".unicodeScalars
        var clean = String(String.UnicodeScalarView(name.unicodeScalars.map {
            $0.value < 32 || $0.value == 127 || forbidden.contains($0) ? "-" : $0
        }))
        while let first = clean.first, first == "." || first == " " { clean.removeFirst() }
        while let last = clean.last, last == "." || last == " " { clean.removeLast() }
        guard !clean.isEmpty else { return "Arquivo" }
        guard length(clean) > 120 else { return clean }
        let ext = (clean as NSString).pathExtension
        guard !ext.isEmpty, length(ext) < 20 else { return shortened(clean, to: 120) }
        return shortened((clean as NSString).deletingPathExtension, to: 119 - length(ext)) + "." + ext
    }

    /// Paths may come back with accents split from their letters, which is longer.
    private static func length(_ text: String) -> Int {
        max(text.utf8.count, text.decomposedStringWithCanonicalMapping.utf8.count)
    }

    private static func shortened(_ text: String, to bytes: Int) -> String {
        var result = text
        while length(result) > bytes { result.removeLast() }
        while let last = result.last, last == "." || last == " " { result.removeLast() }
        return result
    }
}
