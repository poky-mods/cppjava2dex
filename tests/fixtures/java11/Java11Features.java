package com.cj2d.fixtures.j11;

import java.util.ArrayList;
import java.util.List;

public class Java11Features {
    public interface PrivateInterface {
        default String greeting(String name) {
            return decorate(name);
        }

        private String decorate(String name) {
            return "hello," + name;
        }
    }

    public static String run() {
        var names = new ArrayList<String>();
        names.add("alpha");
        names.add("beta");
        var result = new StringBuilder();
        for (var name : names) {
            PrivateInterface impl = new PrivateInterface() {};
            result.append(impl.greeting(name)).append(';');
        }
        var count = names.size();
        return result + "count=" + count;
    }

    public static void main(String[] args) {
        System.out.println(run());
    }
}
