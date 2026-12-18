import SwiftUI
import UIKit

struct EdgeHoverPeekView: UIViewRepresentable {
    let hover: () -> Void
    let swipe: () -> Void
    var tap: (() -> Void)? = nil

    func makeCoordinator() -> Coordinator { Coordinator(self) }

    func makeUIView(context: Context) -> UIView {
        let view = UIView()
        view.addGestureRecognizer(UIHoverGestureRecognizer(
            target: context.coordinator, action: #selector(Coordinator.hovered)))
        let pan = UIPanGestureRecognizer(
            target: context.coordinator, action: #selector(Coordinator.panned))
        view.addGestureRecognizer(pan)
        let tapGesture = UITapGestureRecognizer(
            target: context.coordinator, action: #selector(Coordinator.tapped))
        view.addGestureRecognizer(tapGesture)
        return view
    }

    func updateUIView(_ uiView: UIView, context: Context) {
        context.coordinator.edge = self
    }

    @MainActor
    final class Coordinator: NSObject {
        var edge: EdgeHoverPeekView
        init(_ edge: EdgeHoverPeekView) { self.edge = edge }

        @objc func hovered(_ gesture: UIHoverGestureRecognizer) {
            // The sliding panel can cover this strip without the pointer moving.
            if gesture.state == .began { edge.hover() }
        }

        @objc func panned(_ gesture: UIPanGestureRecognizer) {
            let delta = gesture.translation(in: gesture.view)
            if gesture.state == .ended, delta.x > 20, delta.x > abs(delta.y) {
                edge.swipe()
            }
        }

        @objc func tapped(_ gesture: UITapGestureRecognizer) {
            if gesture.state == .ended { edge.tap?() }
        }
    }
}
