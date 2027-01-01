import CryptoKit
import Network
import XCTest
@testable import TargetBridge

final class TBPairingTests: XCTestCase {
    private let challenge = TBPairingChallenge(
        version: 1, nonce: String(repeating: "0a", count: 32), receiverID: "11111111-2222-3333-4444-555555555555"
    )

    /// The Receiver's check, with the message written out as in pairing.c.
    private func verify(_ signature: String?, key: P256.Signing.PublicKey, code: String) throws -> Bool {
        let hex = try XCTUnwrap(signature)
        let bytes = stride(from: 0, to: hex.count, by: 2).map { offset -> UInt8 in
            let start = hex.index(hex.startIndex, offsetBy: offset)
            return UInt8(hex[start..<hex.index(start, offsetBy: 2)], radix: 16)!
        }
        let text = "TargetBridge pairing v1\n\(challenge.nonce)\n\(challenge.receiverID)\n"
            + TBPairing.hex(key.x963Representation) + "\n\(code)\n"
        return key.isValidSignature(try P256.Signing.ECDSASignature(derRepresentation: Data(bytes)), for: Data(text.utf8))
    }

    func testAnswersChallengeWithAndWithoutCode() throws {
        let key = P256.Signing.PrivateKey()
        let plain = try XCTUnwrap(TBPairing.response(to: challenge, code: nil, senderName: "Mac", key: key))
        XCTAssertNil(plain.codeSignature)
        XCTAssertEqual(plain.publicKey.count, 130)
        XCTAssertTrue(plain.publicKey.hasPrefix("04"))
        XCTAssertTrue(try verify(plain.signature, key: key.publicKey, code: ""))

        let coded = try XCTUnwrap(TBPairing.response(to: challenge, code: "042137", senderName: "Mac", key: key))
        XCTAssertTrue(try verify(coded.signature, key: key.publicKey, code: ""))
        XCTAssertTrue(try verify(coded.codeSignature, key: key.publicKey, code: "042137"))
        XCTAssertFalse(try verify(coded.codeSignature, key: key.publicKey, code: "042138"))
    }

    func testAnswerFitsTheLimitForUnknownMacs() throws {
        let response = try XCTUnwrap(TBPairing.response(
            to: challenge, code: "123456", senderName: String(repeating: "👩‍👩‍👧‍👦", count: 500), key: .init()
        ))
        let packet = try XCTUnwrap(TBMonitorProtocol.makeJSONPacket(type: .authResponse, value: response))
        XCTAssertLessThan(packet.count, 4096)
    }

    func testRejectsMalformedChallenges() {
        var bad = challenge
        bad.version = 2
        XCTAssertNil(TBPairing.response(to: bad, code: nil, senderName: "Mac", key: .init()))
        for nonce in ["", "0A", String(repeating: "0A", count: 32), String(repeating: "\n", count: 64)] {
            bad = challenge
            bad.nonce = nonce
            XCTAssertNil(TBPairing.response(to: bad, code: nil, senderName: "Mac", key: .init()))
        }
        bad = challenge
        bad.receiverID = "a\nb"
        XCTAssertNil(TBPairing.response(to: bad, code: nil, senderName: "Mac", key: .init()))
    }

    func testCodeInput() {
        XCTAssertEqual(TBPairing.normalizedCode(" 042 137 "), "042137")
        XCTAssertEqual(TBPairing.normalizedCode("042-137"), "042137")
        for typed in ["", "12345", "1234567", "12345a", "１２３４５６"] {
            XCTAssertNil(TBPairing.normalizedCode(typed), typed)
        }
    }

    func testKeyIsKeptAndPrivate() throws {
        let directory = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        defer { try? FileManager.default.removeItem(at: directory) }
        let url = directory.appendingPathComponent("TargetBridge/pairing-key")
        let first = try TBPairing.loadOrCreateKey(at: url)
        XCTAssertEqual(try TBPairing.loadOrCreateKey(at: url).rawRepresentation, first.rawRepresentation)
        let mode = try FileManager.default.attributesOfItem(atPath: url.path)[.posixPermissions] as? Int
        XCTAssertEqual(mode, 0o600)

        try Data("damaged".utf8).write(to: url)
        XCTAssertNotEqual(try TBPairing.loadOrCreateKey(at: url).rawRepresentation, first.rawRepresentation)
    }

    func testResults() throws {
        func decode(_ json: String) throws -> TBPairingResult {
            try JSONDecoder().decode(TBPairingResult.self, from: Data(json.utf8))
        }
        XCTAssertEqual(try decode(#"{"status":"code_required"}"#).knownStatus, .codeRequired)
        XCTAssertEqual(try decode(#"{"status":"from_the_future"}"#).knownStatus, .invalid)
        XCTAssertEqual(try decode(#"{"status":"locked","retryAfterSeconds":61}"#).retryAfterMinutes, 2)
        XCTAssertEqual(try decode(#"{"status":"locked"}"#).retryAfterMinutes, 1)
    }
}

/// A Receiver that asks every connection who it is and gives prepared results.
private final class FakeReceiver: @unchecked Sendable {
    private let queue = DispatchQueue(label: "test.fake-receiver")
    private let listener: NWListener
    private var results: [String]
    private var connections: [NWConnection] = []
    private var received: [TBPairingResponse] = []
    private var hellos: [TBMonitorHelloReceiver] = []

    init?(results: [String]) {
        self.results = results
        let parameters = NWParameters.tcp
        parameters.allowLocalEndpointReuse = true
        parameters.requiredLocalEndpoint = .hostPort(host: "127.0.0.1", port: .init(integerLiteral: TBMonitorProtocol.port))
        guard let listener = try? NWListener(using: parameters) else { return nil }
        self.listener = listener
        let started = DispatchSemaphore(value: 0)
        nonisolated(unsafe) var isReady = false
        listener.stateUpdateHandler = { state in
            switch state {
            case .ready: isReady = true; started.signal()
            case .failed, .waiting: started.signal()
            default: break
            }
        }
        listener.newConnectionHandler = { [weak self] in self?.accept($0) }
        listener.start(queue: queue)
        guard started.wait(timeout: .now() + 3) == .success, isReady else { listener.cancel(); return nil }
    }

    func stop() { queue.sync { listener.cancel(); connections.forEach { $0.cancel() } } }
    var connectionCount: Int { queue.sync { connections.count } }
    var answers: [TBPairingResponse] { queue.sync { received } }
    var helloPackets: [TBMonitorHelloReceiver] { queue.sync { hellos } }

    private func accept(_ connection: NWConnection) {
        connections.append(connection)
        connection.start(queue: queue)
        connection.send(content: TBMonitorProtocol.makeJSONPacket(type: .authChallenge, value: TBPairingChallenge(
            version: 1, nonce: String(repeating: "ab", count: 32), receiverID: "fake")), completion: .idempotent)
        receive(connection, Data())
    }

    private func receive(_ connection: NWConnection, _ buffered: Data) {
        connection.receive(minimumIncompleteLength: 1, maximumLength: 65536) { [weak self] data, _, done, error in
            guard let self, let data else { return }
            var buffer = buffered + data
            while let (type, payload) = try? TBMonitorProtocol.drainPacket(from: &buffer) {
                if type == .helloReceiver,
                   let hello = TBMonitorProtocol.decodeJSON(TBMonitorHelloReceiver.self, from: payload) {
                    self.hellos.append(hello)
                }
                guard type == .authResponse,
                      let answer = TBMonitorProtocol.decodeJSON(TBPairingResponse.self, from: payload) else { continue }
                self.received.append(answer)
                let status = self.results.isEmpty ? "accepted" : self.results.removeFirst()
                connection.send(content: TBMonitorProtocol.makeJSONPacket(
                    type: .authResult, value: TBPairingResult(status: status)), completion: .idempotent)
            }
            if !done, error == nil { self.receive(connection, buffer) }
        }
    }
}

@MainActor
final class TBPairingSessionTests: XCTestCase {
    private let addressKey = "fd.tbdisplaysender.receiverIP"
    private var previousAddress: Any?

    override func setUp() async throws { previousAddress = UserDefaults.standard.object(forKey: addressKey) }
    override func tearDown() async throws { UserDefaults.standard.set(previousAddress, forKey: addressKey) }

    private func makeSession() -> TBDisplaySenderSession {
        let session = TBDisplaySenderSession(language: .english, largeCursor: false,
            preventDisplaySleep: false, autoRestartOnWake: false, audioEnabled: false)
        session.localInterfaceIP = "127.0.0.1"
        session.receiverIP = "127.0.0.1"
        let key = P256.Signing.PrivateKey()
        session.pairingKey = { key }
        return session
    }

    private func waitUntil(_ what: String, timeout: TimeInterval = 6, _ condition: () -> Bool) async throws {
        let end = Date().addingTimeInterval(timeout)
        while !condition() {
            guard Date() < end else { XCTFail("timed out: \(what)"); return }
            try await Task.sleep(nanoseconds: 20_000_000)
        }
    }

    func testAsksForTheCodeAndReconnectsWithIt() async throws {
        guard let receiver = FakeReceiver(results: ["code_required", "wrong_code", "code_required"]) else {
            throw XCTSkip("port \(TBMonitorProtocol.port) is in use")
        }
        defer { receiver.stop() }
        let session = makeSession()
        session.keepAlive = true
        defer { session.keepAlive = false; session.stopForAutomaticReconnect() }
        let prompt = TBPairingPrompt.shared

        session.connect()
        try await waitUntil("code window") { prompt.isOpen(session.id) }
        XCTAssertEqual(prompt.notice(for: session.id), TBPairingPrompt.Notice.none)
        XCTAssertTrue(session.statusText.contains("code"), session.statusText)
        XCTAssertEqual(receiver.helloPackets.first?.pairing, 1)
        XCTAssertNil(receiver.answers.first?.codeSignature)

        // Neither "Connect automatically" nor the buttons dial while it is open.
        session.connect()
        session.startCableTest()
        session.stopForAutomaticReconnect()
        try await Task.sleep(nanoseconds: 3_500_000_000)
        XCTAssertEqual(receiver.connectionCount, 1)
        XCTAssertFalse(session.isCableTesting)
        XCTAssertTrue(prompt.isOpen(session.id))

        prompt.enter("111111", for: session.id)
        try await waitUntil("wrong code") { prompt.notice(for: session.id) == .wrongCode }
        XCTAssertNotNil(receiver.answers.last?.codeSignature)

        prompt.enter("222222", for: session.id)
        try await waitUntil("expired code") { prompt.notice(for: session.id) == .expired }

        prompt.enter("333333", for: session.id)
        try await waitUntil("fourth answer") { receiver.answers.count == 4 }
        try await Task.sleep(nanoseconds: 200_000_000)
        XCTAssertTrue(session.isConnected)
        XCTAssertFalse(prompt.isOpen(session.id))
        XCTAssertEqual(Set(receiver.answers.map(\.publicKey)).count, 1)
    }

    func testKeepsTryingOnlyWhereThatCanSucceed() async throws {
        guard let receiver = FakeReceiver(results: ["not_approved", "busy", "locked"]) else {
            throw XCTSkip("port \(TBMonitorProtocol.port) is in use")
        }
        defer { receiver.stop() }
        let session = makeSession()
        session.keepAlive = true
        defer { session.keepAlive = false; session.stopForAutomaticReconnect() }

        session.connect()
        try await waitUntil("retries after not_approved and busy", timeout: 15) { receiver.answers.count == 3 }
        try await waitUntil("refused") { !session.isConnected }
        XCTAssertTrue(session.statusText.contains("isn't pairing"), session.statusText)
        try await Task.sleep(nanoseconds: 3_500_000_000)
        XCTAssertEqual(receiver.connectionCount, 3)
        XCTAssertFalse(TBPairingPrompt.shared.isOpen(session.id))
    }
}
