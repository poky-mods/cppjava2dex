package com.cj2d.fixtures.core;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;

public class Annotations {
    @Retention(RetentionPolicy.RUNTIME)
    @Target({ElementType.TYPE, ElementType.METHOD})
    public @interface Marker {}

    @Retention(RetentionPolicy.RUNTIME)
    @Target({ElementType.TYPE, ElementType.METHOD, ElementType.FIELD, ElementType.PARAMETER})
    public @interface Named {
        String value();
    }

    @Named("field")
    private int count = 7;

    @Marker
    @Named("method")
    public int count(@Named("parameter") int delta) {
        return count + delta;
    }

    public int getCount() {
        return count;
    }
}
