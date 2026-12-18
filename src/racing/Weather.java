package racing;

/** Weather conditions (bonus). Each one scales every car's movement. */
public enum Weather {
    CLEAR(1.00, "Clear"),
    RAIN(0.70, "Rain"),
    FOG(0.50, "Fog");

    public final double factor;
    public final String label;

    Weather(double factor, String label) {
        this.factor = factor;
        this.label = label;
    }
}
