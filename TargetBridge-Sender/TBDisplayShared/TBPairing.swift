import CryptoKit
import Foundation

/// Proves to a Receiver that this is an approved Mac (the other half is
/// pairing.h in the Receiver). Every Sender has its own P-256 key; the Receiver
/// stores only the public part. A Receiver that doesn't know the key yet shows
/// a six-digit code, which has to be entered here once.
struct TBPairingChallenge: Codable {
    var version: Int
    var nonce: String
    var receiverID: String
}

struct TBPairingResponse: Codable {
    var publicKey: String
    var signature: String
    /// The same signature over the challenge and the code; absent without one.
    var codeSignature: String?
    var senderName: String
}

struct TBPairingResult: Codable, Equatable {
    enum Status: String {
        case accepted
        case codeRequired = "code_required"
        case wrongCode = "wrong_code"
        case locked
        case busy
        case notApproved = "not_approved"
        case invalid
    }

    var status: String
    var retryAfterSeconds: Int?

    /// A status this version doesn't know counts as a failure.
    var knownStatus: Status { Status(rawValue: status) ?? .invalid }
    var retryAfterMinutes: Int { max(1, ((retryAfterSeconds ?? 0) + 59) / 60) }
}

enum TBPairing {
    static let version = 1

    /// The text that is signed. Has to match tb_pairing_message() exactly.
    static func message(nonce: String, receiverID: String, publicKey: String, code: String) -> Data {
        Data("TargetBridge pairing v1\n\(nonce)\n\(receiverID)\n\(publicKey)\n\(code)\n".utf8)
    }

    /// nil for a challenge that is malformed or from a newer protocol.
    static func response(
        to challenge: TBPairingChallenge,
        code: String?,
        senderName: String,
        key: P256.Signing.PrivateKey
    ) -> TBPairingResponse? {
        guard challenge.version == version,
              challenge.nonce.utf8.count == 64,
              challenge.nonce.utf8.allSatisfy({ (48...57).contains($0) || (97...102).contains($0) }),
              challenge.receiverID.utf8.count <= 64,
              challenge.receiverID.utf8.allSatisfy({ (0x20...0x7e).contains($0) })
        else { return nil }

        let publicKey = hex(key.publicKey.x963Representation)
        func sign(_ code: String) -> String? {
            let data = message(nonce: challenge.nonce, receiverID: challenge.receiverID,
                               publicKey: publicKey, code: code)
            return (try? key.signature(for: data)).map { hex($0.derRepresentation) }
        }
        guard let signature = sign("") else { return nil }
        return TBPairingResponse(
            publicKey: publicKey,
            signature: signature,
            codeSignature: code.flatMap(sign),
            // Keeps the answer within the Receiver's limit for unknown Macs.
            senderName: String(senderName.prefix(60))
        )
    }

    /// The six digits of what was typed ("123 456" also works), or nil.
    static func normalizedCode(_ typed: String) -> String? {
        let compact = typed.filter { !$0.isWhitespace && $0 != "-" }
        guard compact.utf8.count == 6, compact.utf8.allSatisfy({ (48...57).contains($0) }) else { return nil }
        return compact
    }

    static func hex(_ data: Data) -> String {
        data.map { String(format: "%02x", $0) }.joined()
    }

    /// This Mac's key, created on first use. Kept in a file only this user can
    /// read instead of the keychain, which would ask for permission again after
    /// every update of an app without a fixed signature.
    static func loadOrCreateKey(at url: URL) throws -> P256.Signing.PrivateKey {
        if let data = try? Data(contentsOf: url),
           let key = try? P256.Signing.PrivateKey(rawRepresentation: data) {
            return key
        }
        let key = P256.Signing.PrivateKey()
        let manager = FileManager.default
        let directory = url.deletingLastPathComponent()
        try manager.createDirectory(at: directory, withIntermediateDirectories: true)
        // Created with its final permissions, then moved into place.
        let temporary = directory.appendingPathComponent(".pairing-key-\(UUID().uuidString)")
        guard manager.createFile(atPath: temporary.path, contents: key.rawRepresentation,
                                 attributes: [.posixPermissions: 0o600]) else {
            throw CocoaError(.fileWriteUnknown)
        }
        defer { try? manager.removeItem(at: temporary) }
        guard rename(temporary.path, url.path) == 0 else {
            throw CocoaError(.fileWriteUnknown)
        }
        return key
    }

    static let key: P256.Signing.PrivateKey = {
        let support = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask).first
            ?? FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("Library/Application Support")
        do {
            return try loadOrCreateKey(at: support.appendingPathComponent("TargetBridge/pairing-key"))
        } catch {
            // Works until the app quits; the iMac then asks for a code again.
            NSLog("TargetBridge: the pairing key could not be saved: \(error.localizedDescription)")
            return P256.Signing.PrivateKey()
        }
    }()
}
