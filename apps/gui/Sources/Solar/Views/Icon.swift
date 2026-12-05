import Foundation
import SwiftCrossUI

struct Icon: StyledShape {
    enum Kind {
        case play, modules, account, settings, log, globe, bookmark, search, chevron, back, plus, user, empty
    }

    let kind: Kind
    var strokeColor: Color?
    let fillColor: Color? = nil
    var strokeStyle: StrokeStyle?

    init(_ kind: Kind, color: Color, width: Double = 1.8) {
        self.kind = kind
        strokeColor = color
        strokeStyle = StrokeStyle(width: width, cap: .round, join: .round)
    }

    func path(in bounds: Path.Rect) -> Path {
        let scale = min(bounds.width, bounds.height) / 24
        let origin = SIMD2(bounds.x + (bounds.width - 24 * scale) / 2, bounds.y + (bounds.height - 24 * scale) / 2)
        func p(_ x: Double, _ y: Double) -> SIMD2<Double> { origin + SIMD2(x, y) * scale }
        func circle(_ x: Double, _ y: Double, _ r: Double) -> Path { Path().addCircle(center: p(x, y), radius: r * scale) }
        func line(_ points: (Double, Double)...) -> Path {
            var path = Path().move(to: p(points[0].0, points[0].1))
            for point in points.dropFirst() { path = path.addLine(to: p(point.0, point.1)) }
            return path
        }

        switch kind {
            case .play:
                return circle(12, 12, 9.5).addSubpath(line((10, 8.5), (15.5, 12), (10, 15.5), (10, 8.5)))
            case .modules:
                return line((4, 7), (20, 7)).addSubpath(line((4, 17), (20, 17)))
                    .addSubpath(circle(9, 7, 2.2)).addSubpath(circle(15, 17, 2.2))
            case .account, .user:
                return circle(12, 8.5, 3.8)
                    .addSubpath(
                        Path().move(to: p(4.5, 20)).addCubicCurve(
                            control1: p(5.5, 14.5), control2: p(18.5, 14.5), to: p(19.5, 20))
                    )
            case .settings:
                var path = circle(12, 12, 3.2).addSubpath(circle(12, 12, 7.5))
                for index in 0..<8 {
                    let angle = Double(index) * .pi / 4
                    path = path.addSubpath(
                        line((12 + 7.5 * cos(angle), 12 + 7.5 * sin(angle)), (12 + 9.8 * cos(angle), 12 + 9.8 * sin(angle))))
                }
                return path
            case .log:
                return line((5, 7), (19, 7)).addSubpath(line((5, 12), (19, 12))).addSubpath(line((5, 17), (13, 17)))
            case .globe:
                return circle(12, 12, 9).addSubpath(line((3, 12), (21, 12)))
                    .addSubpath(
                        Path().move(to: p(12, 3)).addCubicCurve(control1: p(7.5, 8), control2: p(7.5, 16), to: p(12, 21)))
                    .addSubpath(
                        Path().move(to: p(12, 3)).addCubicCurve(control1: p(16.5, 8), control2: p(16.5, 16), to: p(12, 21)))
            case .bookmark:
                return line((6.5, 4), (17.5, 4), (17.5, 20), (12, 16), (6.5, 20), (6.5, 4))
            case .search:
                return circle(10.5, 10.5, 6).addSubpath(line((15, 15), (20, 20)))
            case .chevron:
                return line((9.5, 6), (15.5, 12), (9.5, 18))
            case .back:
                return line((14.5, 6), (8.5, 12), (14.5, 18))
            case .plus:
                return line((12, 5), (12, 19)).addSubpath(line((5, 12), (19, 12)))
            case .empty:
                return circle(12, 12, 9).addSubpath(line((8, 12), (16, 12)))
        }
    }
}
