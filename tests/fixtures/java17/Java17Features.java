package com.cj2d.fixtures.j17;

public class Java17Features {
    public record Point(int x, int y) {}

    public sealed interface Shape permits Circle, Square {}

    public static final class Circle implements Shape {
        private final double radius;

        public Circle(double radius) {
            this.radius = radius;
        }

        public double radius() {
            return radius;
        }
    }

    public static final class Square implements Shape {
        private final int side;

        public Square(int side) {
            this.side = side;
        }

        public int side() {
            return side;
        }
    }

    public static String run() {
        var p = new Point(3, 4);
        String text = """
            first
            second
            """;
        Object obj = p;
        String pattern = obj instanceof Point pt
            ? "point:" + pt.x() + "," + pt.y()
            : "other";
        Shape shape = new Circle(2.0);
        String kind = shape instanceof Circle c
            ? "circle:" + c.radius()
            : "square:" + ((Square) shape).side();
        int n = 3;
        String switched = switch (n) {
            case 1, 2 -> "small";
            case 3 -> {
                yield "medium";
            }
            default -> "large";
        };
        return pattern + "|" + kind + "|" + switched + "|" + text.trim().replace('\n', '/');
    }

    public static void main(String[] args) {
        System.out.println(run());
    }
}
