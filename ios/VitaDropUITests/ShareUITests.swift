import XCTest

/// Drives the real share sheet. Run on a simulator with a photo in its library.
final class ShareUITests: XCTestCase {
    func testPhotoReachesTheQueue() throws {
        #if !targetEnvironment(simulator)
        throw XCTSkip("Simulator only: it would touch the person's photos.")
        #endif
        continueAfterFailure = false
        let photos = XCUIApplication(bundleIdentifier: "com.apple.mobileslideshow")
        photos.launch()
        // The news screen of a fresh Photos can take a while to show up.
        let news = photos.buttons.matching(NSPredicate(format: "label IN {'Continue', 'Continuar'}")).firstMatch
        if news.waitForExistence(timeout: 12) { news.tap() }
        let photo = photos.images.matching(NSPredicate(format: "identifier == 'PXGGridLayout-Info'")).firstMatch
        XCTAssertTrue(photo.waitForExistence(timeout: 15), photos.debugDescription)
        photo.tap()
        let share = photos.buttons.matching(NSPredicate(format: "label IN {'Share', 'Compartilhar'}")).firstMatch
        XCTAssertTrue(share.waitForExistence(timeout: 10), photos.debugDescription)
        share.tap()
        var target = photos.cells.matching(NSPredicate(format: "label CONTAINS 'Vita'")).firstMatch
        if !target.waitForExistence(timeout: 10) {
            let more = photos.cells.matching(NSPredicate(format: "label IN {'More', 'Mais'}")).firstMatch
            XCTAssertTrue(more.waitForExistence(timeout: 5), photos.debugDescription)
            more.tap()
            target = photos.descendants(matching: .any).matching(NSPredicate(format: "label CONTAINS 'Enviar ao PS Vita'")).firstMatch
            XCTAssertTrue(target.waitForExistence(timeout: 10), photos.debugDescription)
        }
        target.tap()
        let done = photos.buttons["vitadrop.share.done"]
        XCTAssertTrue(done.waitForExistence(timeout: 20), photos.debugDescription)
        let shot = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
        shot.lifetime = .keepAlways
        add(shot)
        XCTAssertTrue(photos.staticTexts["Arquivo na fila"].exists)
        done.tap()
        let app = XCUIApplication()
        app.launch()
        XCTAssertTrue(app.staticTexts["Há arquivos compartilhados esperando. Pareie seu Vita para enviar."].waitForExistence(timeout: 10), app.debugDescription)
    }
}
