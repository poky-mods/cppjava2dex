package com.cj2d.fixtures.core;

public final class Shapes {
    private Shapes() {}

    public interface Drawable {
        void draw();

        default String describe() {
            return "shape:" + kind();
        }

        String kind();
    }

    public static class Circle implements Drawable {
        private final double radius;

        public Circle(double radius) {
            this.radius = radius;
        }

        public double area() {
            return Math.PI * radius * radius;
        }

        @Override
        public void draw() {
            System.out.println("circle " + radius);
        }

        @Override
        public String kind() {
            return "circle";
        }
    }

    public static class Square implements Drawable {
        private final int side;

        public Square(int side) {
            this.side = side;
        }

        public int area() {
            return side * side;
        }

        @Override
        public void draw() {
            System.out.println("square " + side);
        }

        @Override
        public String kind() {
            return "square";
        }
    }

    public static String render(Drawable d) {
        d.draw();
        return d.describe();
    }
}
