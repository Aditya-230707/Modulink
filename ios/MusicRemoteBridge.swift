// Prototype iOS-side Apple Music adapter; requires an Xcode iOS app target.
// This file is NOT a complete app or a background service.
import Foundation
import MediaPlayer

@MainActor
final class MusicRemoteBridge {
    private let player = MPMusicPlayerController.systemMusicPlayer

    func requestAccess() async -> Bool {
        await withCheckedContinuation { continuation in
            MPMediaLibrary.requestAuthorization { status in
                continuation.resume(returning: status == .authorized)
            }
        }
    }

    struct Snapshot: Codable {
        let title: String
        let artist: String
        let playing: Bool
        let elapsed_ms: Int
        let duration_ms: Int
    }

    func snapshot() -> Snapshot {
        let item = player.nowPlayingItem
        let playing = player.playbackState == .playing
        return Snapshot(
            title: item?.title ?? "",
            artist: item?.artist ?? "",
            playing: playing,
            elapsed_ms: max(0, Int(player.currentPlaybackTime * 1000)),
            duration_ms: max(0, Int((item?.playbackDuration ?? 0) * 1000))
        )
    }

    func handle(command: String) {
        switch command {
        case "play": player.play()
        case "pause": player.pause()
        case "next": player.skipToNextItem()
        case "previous": player.skipToPreviousItem()
        default: break
        }
    }
}
