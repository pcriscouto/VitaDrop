import XCTest

final class HardwareTransferUITests: XCTestCase {
    override func setUpWithError() throws {
        continueAfterFailure = false
    }

    func testConnectionScreenIsPresent() {
        let app = XCUIApplication()
        app.launch()
        XCTAssertTrue(app.descendants(matching: .any)["vitadrop.home"].waitForExistence(timeout: 10))
        let scan = app.buttons.containing(NSPredicate(format: "label CONTAINS %@ OR label CONTAINS %@", "Escanear QR", "Reconectar por QR")).firstMatch
        XCTAssertTrue(scan.exists)
    }

    func testSendPreparedFixture() throws {
        let app = XCUIApplication()
        app.launch()
        XCTAssertTrue(app.descendants(matching: .any)["vitadrop.home"].waitForExistence(timeout: 10))
        sendPreparedFixture(in: app)
    }

    func testSendLargePreparedFixture() throws {
        let app = XCUIApplication()
        app.launch()
        XCTAssertTrue(app.descendants(matching: .any)["vitadrop.home"].waitForExistence(timeout: 10))
        XCTAssertTrue(app.staticTexts["VitaDrop-benchmark-1GiB.bin"].exists, "Only the explicitly prepared benchmark may be sent")
        if app.staticTexts["Verificado"].exists { return }
        let send = app.buttons.containing(NSPredicate(format: "label CONTAINS %@ OR label CONTAINS %@", "Enviar ao Vita", "Retomar envio")).firstMatch
        XCTAssertTrue(send.exists && send.isEnabled)
        send.tap()
        XCTAssertTrue(app.staticTexts["Arquivo recebido e verificado no Vita."].waitForExistence(timeout: 2400))
    }

    func testSimulatorTransfer() throws {
        #if targetEnvironment(simulator)
        guard let qr = ProcessInfo.processInfo.environment["VITADROP_UI_TEST_QR"] else {
            throw XCTSkip("Supply a loopback test receiver to exercise the UI.")
        }
        let app = XCUIApplication()
        app.launch()
        XCTAssertTrue(app.descendants(matching: .any)["vitadrop.home"].waitForExistence(timeout: 10))
        XCTAssertTrue(app.staticTexts["VitaDrop-teste.bin"].exists)
        if app.staticTexts["PS Vita pareado"].exists {
            let loopback = app.staticTexts.containing(NSPredicate(format: "label BEGINSWITH %@", "127.0.0.1:")).firstMatch
            XCTAssertTrue(loopback.exists, "Existing physical pairing must be preserved.")
            forgetTestReceiver(in: app)
        }
        XCTAssertFalse(app.staticTexts["PS Vita pareado"].exists, "Use an unpaired test simulator.")
        app.buttons["Escanear QR Code"].tap()
        let field = app.textFields.firstMatch
        XCTAssertTrue(field.waitForExistence(timeout: 10), app.debugDescription)
        field.tap()
        field.typeText(qr)
        let connect = app.buttons["Conectar"]
        XCTAssertTrue(connect.isEnabled)
        connect.tap()
        XCTAssertTrue(app.staticTexts["PS Vita pareado"].waitForExistence(timeout: 30))
        sendPreparedFixture(in: app)
        forgetTestReceiver(in: app)
        #else
        throw XCTSkip("This test is restricted to the simulator.")
        #endif
    }

    private func forgetTestReceiver(in app: XCUIApplication) {
        // The connection card sits at the end of the scroll view, under the floating tab bar.
        app.swipeUp()
        app.buttons["Esquecer Vita"].tap()
        // iOS presents the confirmation as an action sheet or as a popover; while it is up, only its button is reachable.
        XCTAssertTrue(app.staticTexts["Esquecer Vita?"].waitForExistence(timeout: 5))
        let sheet = app.sheets.buttons["Esquecer Vita"]
        (sheet.exists ? sheet : app.buttons["Esquecer Vita"].firstMatch).tap()
        XCTAssertTrue(app.staticTexts["Conectar PS Vita"].waitForExistence(timeout: 10))
    }

    private func sendPreparedFixture(in app: XCUIApplication) {
        // The integration is authorized only for the synthetic fixture prepared by the developer.
        XCTAssertTrue(app.staticTexts["VitaDrop-teste.bin"].exists, "Prepared test file is missing; no other files will be sent.")
        let alreadyVerified = app.staticTexts["Verificado"].firstMatch
        if alreadyVerified.exists { return }
        XCTAssertTrue(app.staticTexts["PS Vita pareado"].exists, "Scan the current Vita QR and confirm pairing before running the hardware test.")
        let send = app.buttons.containing(NSPredicate(format: "label CONTAINS %@ OR label CONTAINS %@", "Enviar ao Vita", "Retomar envio")).firstMatch
        XCTAssertTrue(send.exists && send.isEnabled, "The test file is not ready to send.")
        send.tap()
        XCTAssertTrue(app.staticTexts["Arquivo recebido e verificado no Vita."].waitForExistence(timeout: 180),
                      "The Vita must confirm the request and report a verified delivery; inspect the displayed error if it fails.")
        XCTAssertTrue(app.staticTexts["Verificado"].exists)
    }
}
