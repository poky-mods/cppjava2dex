package com.cj2d.fixtures.j8;

import java.lang.annotation.ElementType;
import java.lang.annotation.Repeatable;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;
import java.util.Arrays;
import java.util.List;
import java.util.function.Function;
import java.util.function.IntUnaryOperator;
import java.util.function.Predicate;
import java.util.function.Supplier;

@Repeatable(Java8Features.Tags.class)
@Retention(RetentionPolicy.RUNTIME)
@Target(ElementType.TYPE)
@interface Tag {
    String value();
}

@Retention(RetentionPolicy.RUNTIME)
@Target(ElementType.TYPE)
@interface Tags {
    Tag[] value();
}

public class Java8Features {
    @FunctionalInterface
    public interface NamedTask {
        String apply(String input);
    }

    public interface DefaultOps {
        int base();

        default int doubled() {
            return base() * 2;
        }

        static String describe() {
            return "default-ops";
        }
    }

    @Tag("one")
    @Tag("two")
    public static class Impl implements DefaultOps {
        @Override
        public int base() {
            return 21;
        }
    }

    public static String run() {
        NamedTask task = s -> s.toUpperCase() + "!";
        Function<String, Integer> length = String::length;
        Supplier<Impl> factory = Impl::new;
        Predicate<String> nonEmpty = s -> !s.isEmpty();
        IntUnaryOperator square = x -> x * x;

        List<String> words = Arrays.asList("one", "", "three");
        int total = 0;
        for (String w : words) {
            if (nonEmpty.test(w)) {
                total += length.apply(task.apply(w));
            }
        }

        DefaultOps ops = factory.get();
        return task.apply("ok") + ":" + total + ":" + ops.doubled()
             + ":" + DefaultOps.describe() + ":" + square.applyAsInt(7);
    }

    public static void main(String[] args) {
        System.out.println(run());
    }
}
