import Foundation
@main struct LocalTransportTest {
    static func main() {
        if !CodexSource.runCLI() { exit(Bench().run()) }
    }
}
