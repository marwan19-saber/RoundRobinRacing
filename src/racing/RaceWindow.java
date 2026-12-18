package racing;

import javax.swing.*;
import javax.swing.border.EmptyBorder;
import java.awt.*;
import java.awt.event.*;
import java.awt.geom.*;
import java.awt.image.BufferedImage;
import java.util.*;
import java.util.List;
import javax.swing.Timer;
import racing.RaceSnapshot.CarView;
import static java.lang.Math.*;

/**
 * "The scheduler's clock": animated Swing view (designed by Claude, written by Antigravity, v2).
 * Left: top-down oval circuit at night. Right: the Round-Robin scheduler dial, timing tower and
 * event ticker. Reads immutable snapshots only; every Swing call happens on the EDT.
 * Keys: Esc = stop race, M = toggle reduced motion.
 */
public class RaceWindow implements RaceListener {
 private static final Color ASPHALT = c(35, 38, 43), SURF = c(46, 50, 56), TURF = c(47, 74, 58), KERB = c(211, 64, 47);
 private static final Color CREAM = c(236, 235, 230), AMBER = c(242, 169, 59), STEEL = c(141, 162, 181), HAZ = c(228, 72, 62), FLM = c(115, 210, 255);
 private static final Color[] LIV = {c(46, 134, 222), c(232, 74, 95), c(245, 183, 0), c(31, 171, 137), c(155, 93, 229), c(255, 127, 17), c(0, 184, 217), c(195, 211, 80)};

 private volatile Scheduler sched;   // replaced by bind() for each new race
 private final String fMain, fNum;
 private volatile RaceSnapshot latest;
 private RaceSnapshot lastUi;
 private boolean redMot = false, zoomed = false;
 private JButton stopBtn, pauseBtn, newBtn;
 /** "New race" (true) or window closed (false), handed from the EDT to the main thread. */
 private final java.util.concurrent.LinkedBlockingQueue<Boolean> requests = new java.util.concurrent.LinkedBlockingQueue<>();
 private long pauseStartNs = 0, pausedNs = 0;   // keeps the quantum arc frozen during a pause
 private JLabel cycL, trnL, qntL, motL;
 private WxChip wxChip;
 private StagePanel stage;
 private Timer timer;

 private double[] eased = new double[0], rowY = new double[0];
 private double[][] trX = new double[0][0], trY = new double[0][0];
 private boolean[] inBst = new boolean[0];
 private int[] shake = new int[0];
 private int prevTurn = -1, lastTurnNo = -1, tick = 0, flagT = 0, pCur = 0;
 private double hAng = -PI / 2, hFrom = -PI / 2, hTo = -PI / 2, zX = 0, zY = 0;
 private long hSwNs = 0, trnNs = System.nanoTime(), plsNs = 0, zmNs = 0, wxNs = 0;
 private Weather wxFrom = Weather.CLEAR, wxTo = Weather.CLEAR;

 private static final int PCAP = 400;
 private final double[] px = new double[PCAP], py = new double[PCAP], pvx = new double[PCAP], pvy = new double[PCAP], plf = new double[PCAP], pmx = new double[PCAP], psz = new double[PCAP];
 private final Color[] pcol = new Color[PCAP];
 private final int[] pknd = new int[PCAP];

 private RaceWindow(Scheduler sched) {
  this.sched = sched;
  Set<String> fs = new HashSet<>(Arrays.asList(GraphicsEnvironment.getLocalGraphicsEnvironment().getAvailableFontFamilyNames()));
  fMain = fs.contains("Bahnschrift") ? "Bahnschrift" : Font.DIALOG;
  fNum = fs.contains("Bahnschrift SemiCondensed") ? "Bahnschrift SemiCondensed" : fMain;
 }

 public static RaceWindow attach(Scheduler scheduler) {
  RaceWindow w = new RaceWindow(scheduler);
  scheduler.state().addListener(w);
  RaceSnapshot init = scheduler.state().snapshot();
  if (init != null && w.latest == null) w.latest = init;
  SwingUtilities.invokeLater(w::buildGui);
  return w;
 }

 /** Switches this window to a new race. Called from the main thread before scheduler.run(). */
 public void bind(Scheduler s) {
  requests.clear();
  s.state().addListener(this);
  RaceSnapshot init = s.state().snapshot();
  sched = s; latest = init;
  SwingUtilities.invokeLater(() -> {
   lastUi = null; eased = new double[0]; zoomed = false; flagT = 0; prevTurn = -1; lastTurnNo = -1;
   pauseStartNs = 0; pausedNs = 0; Arrays.fill(plf, 0);
   stopBtn.setText("Stop race"); stopBtn.setEnabled(true);
   pauseBtn.setText("Pause"); pauseBtn.setVisible(true); newBtn.setVisible(false);
  });
 }

 /** Blocks the caller until the user asks for a new race (true) or closes the window (false). */
 public boolean awaitNewRace() throws InterruptedException { return requests.take(); }

 @Override public void onRaceUpdate(RaceSnapshot s) { this.latest = s; }

 private void buildGui() {
  JFrame f = new JFrame("Round-Robin Grand Prix");
  f.setDefaultCloseOperation(WindowConstants.DISPOSE_ON_CLOSE);
  f.setSize(1200, 760); f.setMinimumSize(new Dimension(960, 620));
  f.getContentPane().setBackground(ASPHALT); f.setLayout(new BorderLayout());
  f.add(buildHdr(), "North"); f.add(stage = new StagePanel(), "Center");

  JRootPane rp = f.getRootPane();
  rp.getInputMap(JComponent.WHEN_IN_FOCUSED_WINDOW).put(KeyStroke.getKeyStroke(KeyEvent.VK_ESCAPE, 0), "stop");
  rp.getActionMap().put("stop", new AbstractAction() { @Override public void actionPerformed(ActionEvent e) { doStop(); } });
  rp.getInputMap(JComponent.WHEN_IN_FOCUSED_WINDOW).put(KeyStroke.getKeyStroke(KeyEvent.VK_M, 0), "mot");
  rp.getActionMap().put("mot", new AbstractAction() {
   @Override public void actionPerformed(ActionEvent e) { redMot = !redMot; motL.setText(redMot ? "Reduced motion (M)" : "Motion (M)"); }
  });
  rp.getInputMap(JComponent.WHEN_IN_FOCUSED_WINDOW).put(KeyStroke.getKeyStroke(KeyEvent.VK_SPACE, 0), "pause");
  rp.getActionMap().put("pause", new AbstractAction() { @Override public void actionPerformed(ActionEvent e) { doPause(); } });
  rp.getInputMap(JComponent.WHEN_IN_FOCUSED_WINDOW).put(KeyStroke.getKeyStroke(KeyEvent.VK_N, 0), "new");
  rp.getActionMap().put("new", new AbstractAction() { @Override public void actionPerformed(ActionEvent e) { doNew(); } });
  f.addWindowListener(new WindowAdapter() {
   @Override public void windowClosing(WindowEvent e) { sched.requestStop(); requests.offer(false); }
   @Override public void windowClosed(WindowEvent e) { if (timer != null) timer.stop(); }
  });
  timer = new Timer(16, e -> onTick()); timer.start();
  f.setLocationRelativeTo(null); f.setVisible(true);
 }

 private void doPause() { if (pauseBtn.isVisible() && pauseBtn.isEnabled()) sched.togglePause(); }

 private void doNew() { if (newBtn.isVisible()) { newBtn.setVisible(false); requests.offer(true); } }

 private void doStop() {
  if (stopBtn != null && stopBtn.isEnabled()) { stopBtn.setText("Race stopped"); stopBtn.setEnabled(false); }
  sched.requestStop();
 }

 /** Paints every state itself: the Windows look-and-feel draws embossed disabled text and a dotted focus box. */
 @SuppressWarnings("serial")
 private class PitButton extends JButton {
  private final Color base, ink;
  PitButton(String text, Color base, Color ink, int width) {
   super(text); this.base = base; this.ink = ink;
   setContentAreaFilled(false); setBorderPainted(false); setFocusPainted(false); setOpaque(false);
   setCursor(Cursor.getPredefinedCursor(Cursor.HAND_CURSOR));
   Dimension d = new Dimension(width, 32); setPreferredSize(d); setMinimumSize(d);
   // Space is the window-wide pause key; by default it would click whichever button has focus (e.g. Stop).
   getInputMap().put(KeyStroke.getKeyStroke("SPACE"), "none");
   getInputMap().put(KeyStroke.getKeyStroke("released SPACE"), "none");
  }

  @Override protected void paintComponent(Graphics g) {
   Graphics2D g2 = aa(g);
   int x = 3, y = 3, w = max(1, getWidth() - 6), h = max(1, getHeight() - 6);
   Color fill = !isEnabled() ? SURF : getModel().isPressed() ? mix(base, Color.BLACK, 0.18) : getModel().isRollover() ? mix(base, Color.WHITE, 0.12) : base;
   g2.setColor(fill); g2.fillRoundRect(x, y, w, h, 8, 8);
   if (isFocusOwner() && isEnabled()) {
    g2.setColor(AMBER); g2.setStroke(new BasicStroke(2f));
    g2.drawRoundRect(x - 2, y - 2, w + 4, h + 4, 10, 10);
   }
   g2.setColor(isEnabled() ? ink : STEEL); g2.setFont(fnt(Font.BOLD, 13));
   FontMetrics fm = g2.getFontMetrics(); String tx = getText();
   g2.drawString(tx, (getWidth() - fm.stringWidth(tx)) / 2, (getHeight() + fm.getAscent() - fm.getDescent()) / 2);
   g2.dispose();
  }
 }

 private JPanel buildHdr() {
  JPanel h = new JPanel(new BorderLayout(12, 0)); h.setBackground(c(28, 31, 36));
  h.setBorder(BorderFactory.createCompoundBorder(BorderFactory.createMatteBorder(0, 0, 1, 0, c(56, 61, 69)), new EmptyBorder(9, 16, 9, 16)));
  JPanel l = new JPanel(new FlowLayout(0, 16, 2)); l.setOpaque(false);
  JLabel t = new JLabel("Round-Robin Grand Prix"); t.setForeground(CREAM); t.setFont(fnt(1, 18));
  l.add(t); l.add(cycL = hl("Cycle 0", CREAM, true)); l.add(trnL = hl("Turn 0", STEEL, true));
  l.add(qntL = hl("300 ms", STEEL, true)); l.add(wxChip = new WxChip());

  JPanel r = new JPanel(new FlowLayout(2, 10, 0)); r.setOpaque(false);
  motL = hl("Motion (M)", STEEL, false); motL.setFont(fnt(0, 12)); r.add(motL);
  pauseBtn = new PitButton("Pause", c(70, 78, 90), CREAM, 104); pauseBtn.addActionListener(e -> doPause());
  stopBtn = new PitButton("Stop race", KERB, CREAM, 126); stopBtn.addActionListener(e -> doStop());
  newBtn = new PitButton("New race", AMBER, ASPHALT, 112); newBtn.addActionListener(e -> doNew()); newBtn.setVisible(false);
  r.add(pauseBtn); r.add(stopBtn); r.add(newBtn); h.add(l, "Center"); h.add(r, "East");
  return h;
 }

 private JLabel hl(String s, Color col, boolean num) { JLabel l = new JLabel(s); l.setForeground(col); l.setFont(new Font(num ? fNum : fMain, 1, 14)); return l; }

 private void onTick() {
  tick++; long now = System.nanoTime(); RaceSnapshot snap = latest;
  if (snap == null) return;
  List<CarView> cars = safe(snap.cars()); int n = cars.size();
  if (snap.paused() && pauseStartNs == 0) pauseStartNs = now;
  else if (!snap.paused() && pauseStartNs != 0) { pausedNs += now - pauseStartNs; pauseStartNs = 0; }
  ensure(n, cars); stage.geom(stage.getWidth(), stage.getHeight(), n);
  double fin = max(1.0, snap.finishLine());

  for (int i = 0; i < n; i++) {
   CarView v = cars.get(i);
   double tgt = v.status() == CarStatus.FINISHED ? fin * (1.012 + 0.008 * max(0, safe(snap.finishOrder()).indexOf(v.name()))) : v.position();
   double d = tgt - eased[i]; eased[i] += abs(d) < 0.015 ? d : d * 0.22;
   double f = clamp(eased[i] / fin, 0, 1);
   boolean b = inBoost(f);
   if (b && !inBst[i] && !redMot) { double[] pt = stage.carPt(i, f); for (int k = 0; k < 12; k++) spawn(pt[0], pt[1], rnd(2.8), rnd(2.8), AMBER, 22, 3.5, 0); }
   inBst[i] = b;
   if (v.status() == CarStatus.BLOCKED && shake[i] == 0) shake[i] = 16;
   else if (v.status() != CarStatus.BLOCKED) shake[i] = 0;
   else if (shake[i] > 1) shake[i]--;

   boolean run = v.status() == CarStatus.RUNNING || (v.id() == snap.currentTurnId() && !snap.raceOver());
   if (run && !redMot && !snap.paused()) {
    double[] pt = stage.carPt(i, f);
    if (v.turnFactor() >= 1.4) spawn(pt[0] - cos(pt[2]) * 16, pt[1] - sin(pt[2]) * 16, -cos(pt[2]) * 2.2 + rnd(0.8), -sin(pt[2]) * 2.2 + rnd(0.8), FLM, 14, 4.5, 2);
    else if (v.turnFactor() <= 0.6 && tick % 2 == 0) spawn(pt[0] - cos(pt[2]) * 14, pt[1] - sin(pt[2]) * 14, rnd(0.5), -0.4 + rnd(0.4), c(165, 174, 184), 32, 6, 1);
   }
  }

  // A new turn (detected by turn number, so a car running twice in a row also restarts the quantum arc).
  if (snap.turnNumber() != lastTurnNo && snap.currentTurnId() >= 0 && n > 0 && !snap.raceOver()) {
   lastTurnNo = snap.turnNumber(); pausedNs = 0;
   prevTurn = snap.currentTurnId(); trnNs = now; hFrom = hAng;
   double raw = -PI / 2 + (prevTurn + 0.5) * (2 * PI / n), del = raw - hFrom;
   while (del <= 0) del += 2 * PI;
   if (del > 2 * PI) del -= 2 * PI;
   hTo = hFrom + del; hSwNs = now; plsNs = now;
  }
  double ht = clamp((now - hSwNs) / 250_000_000.0, 0, 1), c1 = 1.70158, c3 = c1 + 1;
  hAng = hFrom + (hTo - hFrom) * (ht >= 1 ? 1 : 1 + c3 * pow(ht - 1, 3) + c1 * pow(ht - 1, 2));

  if (snap.winner() != null && !zoomed) {
   zoomed = true; flagT = 140; zmNs = now;
   for (int i = 0; i < n; i++) if (cars.get(i).name().equals(snap.winner())) {
    double[] pt = stage.carPt(i, clamp(eased[i] / fin, 0, 1)); zX = pt[0]; zY = pt[1];
    if (!redMot) for (int k = 0; k < 55; k++) spawn(pt[0], pt[1], rnd(4), rnd(4) - 1, LIV[k % LIV.length], 55, 5, 0);
   }
  }
  if (flagT > 0) flagT--;

  if (!snap.paused()) for (int i = 0; i < PCAP; i++) if (plf[i] > 0) {
   px[i] += pvx[i]; py[i] += pvy[i];
   if (pknd[i] == 1) { pvx[i] *= 0.96; pvy[i] -= 0.03; } else { pvx[i] *= 0.95; pvy[i] *= 0.95; }
   plf[i]--;
  }

  if (snap != lastUi) {
   lastUi = snap;
   cycL.setText("Cycle " + snap.cycle()); trnL.setText("Turn " + snap.turnNumber()); qntL.setText(snap.quantumMs() + " ms");
   Weather w = snap.weather() != null ? snap.weather() : Weather.CLEAR;
   if (w != wxTo) { wxFrom = wxTo; wxTo = w; wxNs = now; }
   wxChip.setW(w);
   pauseBtn.setText(snap.paused() ? "Resume" : "Pause");
   if (snap.raceOver()) {
    stopBtn.setText(snap.winner() != null ? "Race finished" : "Race stopped"); stopBtn.setEnabled(false);
    pauseBtn.setVisible(false); newBtn.setVisible(true);
   }
  }
  List<CarView> ord = sortCars(cars, safe(snap.finishOrder()));
  for (int s = 0; s < ord.size(); s++) { int id = ord.get(s).id(); if (id >= 0 && id < rowY.length) rowY[id] += (s * 28.0 - rowY[id]) * 0.22; }
  stage.repaint();
 }

 private void ensure(int n, List<CarView> cars) {
  if (eased.length == n) return;
  eased = new double[n]; rowY = new double[n]; inBst = new boolean[n]; shake = new int[n];
  trX = new double[n][12]; trY = new double[n][12];
  for (int i = 0; i < n; i++) { eased[i] = cars.get(i).position(); rowY[i] = i * 28.0; }
 }

 private boolean inBoost(double f) {
  if (sched.state().config != null && !sched.state().config.boostZones) return false;
  for (double[] z : Car.BOOST_ZONES) if (f >= z[0] && f <= z[1]) return true;
  return false;
 }

 private void spawn(double x, double y, double vx, double vy, Color col, double life, double sz, int kind) {
  if (redMot) return;
  int i = pCur; pCur = (pCur + 1) % PCAP;
  px[i] = x; py[i] = y; pvx[i] = vx; pvy[i] = vy; plf[i] = life; pmx[i] = life; psz[i] = sz; pcol[i] = col; pknd[i] = kind;
 }

 private static double rnd(double r) { return (random() * 2 - 1) * r; }
 private static double clamp(double v, double lo, double hi) { return max(lo, min(hi, v)); }
 private static Color c(int r, int g, int b) { return new Color(r, g, b); }
 private static Color ca(Color col, int a) { return new Color(col.getRed(), col.getGreen(), col.getBlue(), (int) clamp(a, 0, 255)); }
 private Font fnt(int st, int sz) { return new Font(fMain, st, sz); }
 private Font nfnt(int st, int sz) { return new Font(fNum, st, sz); }
 private static Color mix(Color a, Color b, double t) {
  return new Color((int) (a.getRed() + (b.getRed() - a.getRed()) * t), (int) (a.getGreen() + (b.getGreen() - a.getGreen()) * t), (int) (a.getBlue() + (b.getBlue() - a.getBlue()) * t));
 }
 private static Color liv(int id) { return LIV[floorMod(id, LIV.length)]; }
 private static <T> List<T> safe(List<T> l) { return l != null ? l : List.of(); }

 private static Graphics2D aa(Graphics g) {
  Graphics2D g2 = (Graphics2D) g.create();
  g2.setRenderingHint(RenderingHints.KEY_ANTIALIASING, RenderingHints.VALUE_ANTIALIAS_ON);
  g2.setRenderingHint(RenderingHints.KEY_TEXT_ANTIALIASING, RenderingHints.VALUE_TEXT_ANTIALIAS_ON);
  return g2;
 }

 private static List<CarView> sortCars(List<CarView> cars, List<String> fin) {
  List<CarView> l = new ArrayList<>(cars);
  l.sort(Comparator.comparingInt((CarView v) -> { int i = fin.indexOf(v.name()); return i >= 0 ? i : 99999; })
      .thenComparing(Comparator.comparingDouble(CarView::position).reversed()));
  return l;
 }

 @SuppressWarnings("serial")
 private class WxChip extends JPanel {
  private Weather w = Weather.CLEAR;
  WxChip() { setOpaque(false); setPreferredSize(new Dimension(170, 28)); }
  void setW(Weather nw) { if (w != nw) { w = nw; repaint(); } }

  @Override protected void paintComponent(Graphics g) {
   super.paintComponent(g); Graphics2D g2 = aa(g);
   g2.setColor(c(38, 42, 48)); g2.fillRoundRect(0, 0, getWidth() - 1, getHeight() - 1, 14, 14);
   g2.setColor(c(64, 70, 80)); g2.drawRoundRect(0, 0, getWidth() - 1, getHeight() - 1, 14, 14);
   int cx = 16, cy = 14;
   if (w == Weather.CLEAR) {
    g2.setColor(AMBER); g2.fillOval(cx - 4, cy - 4, 8, 8);
    for (int i = 0; i < 8; i++) { double a = i * PI / 4; g2.drawLine((int) (cx + cos(a) * 6), (int) (cy + sin(a) * 6), (int) (cx + cos(a) * 8), (int) (cy + sin(a) * 8)); }
   } else if (w == Weather.RAIN) {
    g2.setColor(STEEL); g2.fillOval(cx - 6, cy - 5, 8, 6); g2.fillOval(cx - 1, cy - 7, 8, 7);
    g2.setColor(FLM); g2.setStroke(new BasicStroke(1.5f));
    for (int dx : new int[]{-3, 1, 5}) g2.drawLine(cx + dx, cy + 3, cx + dx - 2, cy + 7);
   } else {
    g2.setColor(CREAM); g2.setStroke(new BasicStroke(1.8f, 1, 1));
    for (int dy : new int[]{-4, 0, 4}) g2.drawLine(cx - 6, cy + dy, cx + 6, cy + dy);
   }
   g2.setColor(CREAM); g2.setFont(fnt(0, 12)); g2.drawString(String.format("%s, speed x%.1f", w.label, w.factor), 30, 18); g2.dispose();
  }
 }

 @SuppressWarnings("serial")
 private class StagePanel extends JPanel {
  private BufferedImage statImg, fogImg;
  private int cW = -1, cH = -1, cN = -1;
  private double tcx, tcy, str, rIn, lnW;

  StagePanel() { setBackground(ASPHALT); }

  /** Point on lane i at lap fraction frac: {x, y, heading}. Lap = bottom straight, right bend, top straight, left bend. */
  double[] carPt(int i, double frac) {
   double rl = rIn + (i + 0.5) * lnW, P = 2 * str + 2 * PI * rl, s = (frac % 1.0) * P;
   if (s < 0) s += P;
   double hs = str / 2, arc = PI * rl;
   if (s < hs) return new double[]{tcx + s, tcy + rl, 0};
   if ((s -= hs) < arc) { double a = s / rl; return new double[]{tcx + hs + rl * sin(a), tcy + rl * cos(a), -a}; }
   if ((s -= arc) < str) return new double[]{tcx + hs - s, tcy - rl, PI};
   if ((s -= str) < arc) { double a = s / rl; return new double[]{tcx - hs - rl * sin(a), tcy - rl * cos(a), PI - a}; }
   return new double[]{tcx - hs + (s - arc), tcy + rl, 0};
  }

  void geom(int w, int h, int n) {
   if (w <= 0 || h <= 0 || n <= 0) return;
   int tw = (int) (w * 0.64); tcx = tw * 0.5; tcy = h * 0.51;
   double rx = tw * 0.45, rOut = min(h * 0.41, rx * 0.44);
   str = max(40, (rx - rOut) * 2); lnW = max(12, min(26, rOut * 0.55 / n)); rIn = max(24, rOut - n * lnW);
   if (statImg == null || cW != w || cH != h || cN != n) { cW = w; cH = h; cN = n; buildStatic(tw, h, n); }
  }

  private void buildStatic(int tw, int h, int n) {
   statImg = new BufferedImage(max(1, tw), max(1, h), BufferedImage.TYPE_INT_ARGB);
   Graphics2D g = statImg.createGraphics(); g.setRenderingHint(RenderingHints.KEY_ANTIALIASING, RenderingHints.VALUE_ANTIALIAS_ON);
   double rOut = rIn + n * lnW, hs = str / 2;
   Shape out = stad(tcx, tcy, hs, rOut), in = stad(tcx, tcy, hs, rIn);

   g.setColor(KERB); g.setStroke(new BasicStroke(7f)); g.draw(out); g.draw(in);
   g.setColor(CREAM); g.setStroke(new BasicStroke(7f, 0, 0, 10f, new float[]{12f, 12f}, 0f)); g.draw(out); g.draw(in);
   Area ta = new Area(out); ta.subtract(new Area(in)); g.setColor(SURF); g.fill(ta);

   Shape oc = g.getClip(); g.setClip(in); g.setColor(TURF); g.fill(in);
   g.setColor(ca(CREAM, 12));
   for (int sx = (int) (tcx - hs - rIn); sx < tcx + hs + rIn; sx += 26) g.fillRect(sx, (int) (tcy - rIn), 13, (int) (2 * rIn));
   g.setClip(oc);

   g.setColor(ca(CREAM, 40)); g.setStroke(new BasicStroke(1f, 0, 0, 10f, new float[]{7f, 7f}, 0f));
   for (int i = 1; i < n; i++) g.draw(stad(tcx, tcy, hs, rIn + i * lnW));

   if (sched.state().config == null || sched.state().config.boostZones) {
    g.setColor(ca(AMBER, 175)); g.setStroke(new BasicStroke(2f, 1, 1));
    for (double[] z : Car.BOOST_ZONES) for (double f = z[0] + 0.01; f < z[1]; f += 0.022) for (int i = 0; i < n; i++) {
     double[] p = carPt(i, f); AffineTransform at = g.getTransform(); g.translate(p[0], p[1]); g.rotate(p[2]);
     g.drawPolyline(new int[]{-4, 2, -4}, new int[]{-4, 0, 4}, 3); g.setTransform(at);
    }
   }

   int gx = (int) tcx, gy1 = (int) (tcy + rIn), gy2 = (int) (tcy + rOut);
   for (int y = gy1, r = 0; y < gy2; y += 6, r++) for (int col = 0; col < 2; col++) {
    g.setColor((r + col) % 2 == 0 ? CREAM : ASPHALT); g.fillRect(gx - 6 + col * 6, y, 6, min(6, gy2 - y));
   }
   g.setColor(c(68, 74, 84)); g.setStroke(new BasicStroke(3f)); g.drawLine(gx, gy1 - 8, gx, gy2 + 8);
   g.dispose();
  }

  private Shape stad(double cx, double cy, double hs, double r) {
   Path2D p = new Path2D.Double(); p.moveTo(cx - hs, cy + r); p.lineTo(cx + hs, cy + r);
   p.append(new Arc2D.Double(cx + hs - r, cy - r, 2 * r, 2 * r, -90, 180, 0), true); p.lineTo(cx - hs, cy - r);
   p.append(new Arc2D.Double(cx - hs - r, cy - r, 2 * r, 2 * r, 90, 180, 0), true); p.closePath(); return p;
  }

  @Override protected void paintComponent(Graphics g) {
   super.paintComponent(g); Graphics2D g2 = aa(g);
   int w = getWidth(), h = getHeight(); g2.setColor(ASPHALT); g2.fillRect(0, 0, w, h);
   RaceSnapshot snap = latest; List<CarView> cars = snap != null ? safe(snap.cars()) : List.of();
   if (snap == null || cars.isEmpty()) {
    g2.setColor(STEEL); g2.setFont(fnt(0, 14)); String m = "Waiting for race cars";
    g2.drawString(m, (w - g2.getFontMetrics().stringWidth(m)) / 2, h / 2); g2.dispose(); return;
   }

   int n = cars.size(); ensure(n, cars); geom(w, h, n);
   long now = System.nanoTime(); double fin = max(1.0, snap.finishLine()); int tw = (int) (w * 0.64);
   AffineTransform rootAt = g2.getTransform();
   Shape rootClip = g2.getClip();
   g2.clipRect(0, 0, tw, h);   // keep weather and particles inside the track area
   if (zoomed && !redMot && zmNs > 0) {
    double zt = (now - zmNs) / 1_200_000_000.0;
    if (zt < 1.0) { double z = 1.0 + 0.06 * sin(zt * PI); g2.translate(zX * (1 - z), zY * (1 - z)); g2.scale(z, z); }
   }
   if (statImg != null) g2.drawImage(statImg, 0, 0, null);
   if (flagT > 0) {
    int gx = (int) tcx, gy = (int) (tcy + rIn) - 10;
    g2.setColor(AMBER); g2.fillRect(gx - 2, gy - 16, 16, 10 + (int) (sin(tick * 0.4) * 2));
   }

   double wxT = clamp((now - wxNs) / 600_000_000.0, 0, 1);
   double rainA = wxTo == Weather.RAIN ? wxT : wxFrom == Weather.RAIN ? 1 - wxT : 0;
   double fogA = wxTo == Weather.FOG ? wxT : wxFrom == Weather.FOG ? 1 - wxT : 0;
   double clrA = wxTo == Weather.CLEAR ? wxT : wxFrom == Weather.CLEAR ? 1 - wxT : 0;
   if (rainA > 0.02) { g2.setColor(ca(c(12, 18, 28), (int) (95 * rainA))); g2.fillRect(0, 0, tw, h); }
   if (clrA > 0.02) for (double[] p : new double[][]{{0.15, 0.15}, {0.85, 0.15}, {0.15, 0.85}, {0.85, 0.85}}) {
    g2.setPaint(new RadialGradientPaint((float) (tw * p[0]), (float) (h * p[1]), (float) (tw * 0.38), new float[]{0f, 1f}, new Color[]{ca(CREAM, (int) (36 * clrA)), ca(CREAM, 0)}));
    g2.fillRect(0, 0, tw, h);
   }

   double[][] carXY = new double[n][2];
   for (int i = 0; i < n; i++) {
    CarView v = cars.get(i);
    double f = v.status() == CarStatus.FINISHED ? 1.015 + 0.008 * max(0, safe(snap.finishOrder()).indexOf(v.name())) : clamp(eased[i] / fin, 0, 1);
    double[] pt = carPt(i, f);
    if (v.status() == CarStatus.WAITING) { pt[0] += sin(tick * 0.9 + i * 1.7) * 0.6; pt[1] += cos(tick * 1.1 + i) * 0.6; }
    if (v.status() == CarStatus.BLOCKED && !redMot && shake[i] > 1) pt[0] += sin(tick * 1.7) * 2.2;
    carXY[i][0] = pt[0]; carXY[i][1] = pt[1];

    boolean run = v.status() == CarStatus.RUNNING || (v.id() == snap.currentTurnId() && !snap.raceOver());
    if (run && !redMot) {
     System.arraycopy(trX[i], 0, trX[i], 1, 11); System.arraycopy(trY[i], 0, trY[i], 1, 11);
     trX[i][0] = pt[0]; trY[i][0] = pt[1];
     for (int t = 1; t < 12; t++) if (trX[i][t] > 0) { g2.setColor(ca(AMBER, (int) (55 * (1 - t / 12.0)))); g2.fillOval((int) trX[i][t] - 6, (int) trY[i][t] - 6, 12, 12); }
    }
    if (rainA > 0.1) drawCar(g2, v, pt[0], pt[1] + 7, pt[2], true, false, rainA);
    drawCar(g2, v, pt[0], pt[1], pt[2], false, run, 1.0);
   }

   for (int i = 0; i < PCAP; i++) if (plf[i] > 0) {
    g2.setColor(ca(pcol[i], (int) (220 * plf[i] / pmx[i]))); int sz = (int) psz[i];
    g2.fillOval((int) px[i] - sz / 2, (int) py[i] - sz / 2, sz, sz);
   }
   if (rainA > 0.02) {
    g2.setColor(ca(FLM, (int) (130 * rainA))); g2.setStroke(new BasicStroke(1.2f));
    for (int r = 0; r < 65; r++) { int rx = (r * 79 + tick * 7) % max(1, tw), ry = (r * 47 + tick * 15) % max(1, h); g2.drawLine(rx, ry, rx - 6, min(h, ry + 14)); }
   }
   if (fogA > 0.02) drawFog(g2, tw, h, carXY, fogA);
   if (snap.paused() && !snap.raceOver()) {
    g2.setColor(ca(ASPHALT, 200)); g2.fillRect(0, h / 2 - 44, tw, 88);
    g2.setColor(CREAM); g2.setFont(fnt(1, 28)); String pm = "Paused";
    g2.drawString(pm, (tw - g2.getFontMetrics().stringWidth(pm)) / 2, h / 2 + 4);
    g2.setColor(STEEL); g2.setFont(fnt(0, 13)); String ps = "Press Space or Resume to continue";
    g2.drawString(ps, (tw - g2.getFontMetrics().stringWidth(ps)) / 2, h / 2 + 28);
   }
   g2.setTransform(rootAt);
   g2.setClip(rootClip);

   int rx = tw + 12, rw = w - rx - 16, dR = min(rw / 2 - 14, (int) (h * 0.22)), dcx = rx + rw / 2, dcy = 20 + dR;
   drawDial(g2, dcx, dcy, dR, snap, cars, now);
   double pt = (now - plsNs) / 300_000_000.0;
   if (pt >= 0 && pt < 1 && prevTurn >= 0 && prevTurn < n && !redMot && !snap.raceOver()) {
    double sx = dcx + cos(hTo) * dR * 0.8, sy = dcy + sin(hTo) * dR * 0.8, ex = carXY[prevTurn][0], ey = carXY[prevTurn][1];
    double qx = (sx + ex) / 2, qy = min(sy, ey) - 60, u = 1 - pt;
    g2.setColor(ca(AMBER, (int) (200 * (1 - pt)))); g2.setStroke(new BasicStroke(2f));
    g2.draw(new QuadCurve2D.Double(sx, sy, qx, qy, ex, ey));
    g2.setColor(CREAM); g2.fillOval((int) (u * u * sx + 2 * u * pt * qx + pt * pt * ex) - 5, (int) (u * u * sy + 2 * u * pt * qy + pt * pt * ey) - 5, 10, 10);
   }

   int twY = dcy + dR + 24, tkH = 92, twH = max(80, h - twY - tkH - 18);
   drawTower(g2, rx, twY, rw, twH, snap, cars);
   drawTicker(g2, rx, twY + twH + 10, rw, snap);
   if (snap.raceOver()) drawPodium(g2, tw, h, snap, cars);
   g2.dispose();
  }

  private void drawFog(Graphics2D g2, int tw, int h, double[][] carXY, double fogA) {
   if (fogImg == null || fogImg.getWidth() != tw || fogImg.getHeight() != h) fogImg = new BufferedImage(max(1, tw), max(1, h), BufferedImage.TYPE_INT_ARGB);
   Graphics2D fg = fogImg.createGraphics(); fg.setComposite(AlphaComposite.Src);
   fg.setColor(ca(c(188, 198, 208), (int) (185 * fogA))); fg.fillRect(0, 0, tw, h);
   fg.setComposite(AlphaComposite.DstOut);
   for (double[] p : carXY) {
    fg.setPaint(new RadialGradientPaint((float) p[0], (float) p[1], 75f, new float[]{0f, 1f}, new Color[]{c(0, 0, 0), ca(c(0, 0, 0), 0)}));
    fg.fillOval((int) p[0] - 75, (int) p[1] - 75, 150, 150);
   }
   fg.dispose(); g2.drawImage(fogImg, 0, 0, null);
   g2.setColor(ca(CREAM, (int) (26 * fogA)));
   for (int f = 0; f < 4; f++) g2.fillRoundRect(((f * 190 + tick) % (tw + 200)) - 200, f * h / 4, 210, h / 5, 40, 40);
  }

  private void drawCar(Graphics2D g2, CarView v, double x, double y, double ang, boolean refl, boolean run, double alpha) {
   AffineTransform at = g2.getTransform(); g2.translate(x, y); g2.rotate(ang);
   if (run && !refl) { g2.setColor(ca(AMBER, 100)); g2.fillRoundRect(-17, -11, 34, 22, 8, 8); }
   Color col = liv(v.id()); int a = refl ? (int) (55 * alpha) : 255;
   g2.setColor(ca(c(20, 22, 26), a)); for (int tx : new int[]{-10, 6}) { g2.fillRect(tx, -9, 6, 3); g2.fillRect(tx, 6, 6, 3); }
   g2.setColor(ca(col, a)); g2.fillRoundRect(-14, -6, 24, 12, 4, 4);
   g2.fillPolygon(new int[]{8, 16, 8}, new int[]{-5, 0, 5}, 3);
   g2.fillRect(-15, -8, 4, 16); g2.fillRect(11, -7, 3, 14);
   g2.setColor(ca(ASPHALT, a)); g2.fillOval(-3, -3, 8, 6); g2.setTransform(at);
   if (!refl) {
    if (v.status() == CarStatus.BLOCKED) {
     int tx = (int) x, ty = (int) y - 16; g2.setColor(ca(HAZ, (int) (170 + 80 * sin(tick * 0.35))));
     g2.fillPolygon(new int[]{tx, tx - 6, tx + 6}, new int[]{ty - 8, ty + 2, ty + 2}, 3);
    } else if (v.status() == CarStatus.FINISHED) {
     int pl = safe(latest.finishOrder()).indexOf(v.name()) + 1;
     if (pl > 0) { g2.setColor(CREAM); g2.setFont(nfnt(1, 11)); g2.drawString("" + pl, (int) x - 3, (int) y - 12); }
    }
   }
  }

  private void drawDial(Graphics2D g2, int cx, int cy, int r, RaceSnapshot snap, List<CarView> cars, long now) {
   int n = cars.size(); double step = 360.0 / n, inR = r * 0.54;
   for (int i = 0; i < n; i++) {
    CarView v = cars.get(i); double deg = 90 - (i + 1) * step;
    boolean fin = v.status() == CarStatus.FINISHED, blk = v.status() == CarStatus.BLOCKED;
    Color col = fin ? c(72, 78, 86) : blk && (tick / 6) % 2 == 0 ? HAZ : liv(v.id());
    g2.setColor(ca(col, fin ? 120 : 210)); g2.fill(new Arc2D.Double(cx - r, cy - r, 2 * r, 2 * r, deg, step - 1.5, Arc2D.PIE));
    double mid = -PI / 2 + (i + 0.5) * (2 * PI / n);
    int lx = (int) (cx + cos(mid) * r * 0.77), ly = (int) (cy + sin(mid) * r * 0.77);
    g2.setColor(CREAM); g2.setFont(fnt(1, 11));
    String nm = v.name().length() > 6 ? v.name().substring(0, 5) : v.name();
    g2.drawString(nm, lx - g2.getFontMetrics().stringWidth(nm) / 2, ly + 4);
    if (fin) for (int cr = 0; cr < 2; cr++) for (int cc = 0; cc < 2; cc++) {
     g2.setColor((cr + cc) % 2 == 0 ? CREAM : ASPHALT); g2.fillRect(lx - 4 + cc * 4, ly + 7 + cr * 4, 4, 4);
    } else if (blk) { g2.setColor(AMBER); g2.fillPolygon(new int[]{lx, lx - 5, lx + 5}, new int[]{ly + 6, ly + 14, ly + 14}, 3); }
   }
   if (!snap.raceOver() && snap.currentTurnId() >= 0 && snap.currentTurnId() < n) {
    long used = now - trnNs - pausedNs - (pauseStartNs > 0 ? now - pauseStartNs : 0);
    double q = clamp(used / (max(1, snap.quantumMs()) * 1_000_000.0), 0, 1);
    g2.setColor(AMBER); g2.setStroke(new BasicStroke(4f, 1, 1));
    g2.draw(new Arc2D.Double(cx - r - 5, cy - r - 5, 2 * (r + 5), 2 * (r + 5), 90 - snap.currentTurnId() * step, -step * q, 0));
   }
   g2.setColor(ASPHALT); g2.fillOval((int) (cx - inR), (int) (cy - inR), (int) (2 * inR), (int) (2 * inR));
   g2.setColor(c(56, 61, 69)); g2.setStroke(new BasicStroke(1.5f)); g2.drawOval((int) (cx - inR), (int) (cy - inR), (int) (2 * inR), (int) (2 * inR));
   if (!snap.raceOver()) {
    g2.setColor(AMBER); g2.setStroke(new BasicStroke(4f, 1, 1));
    g2.drawLine(cx, cy, (int) (cx + cos(hAng) * r * 0.62), (int) (cy + sin(hAng) * r * 0.62));
   }
   g2.setColor(ASPHALT); g2.fillOval((int) (cx - inR * 0.72), (int) (cy - inR * 0.72), (int) (inR * 1.44), (int) (inR * 1.44));
   g2.setColor(CREAM); g2.setFont(nfnt(1, 20)); String ct = "Cycle " + snap.cycle();
   g2.drawString(ct, cx - g2.getFontMetrics().stringWidth(ct) / 2, cy - 2);
   g2.setColor(STEEL); g2.setFont(nfnt(0, 12)); String tt = "Turn " + snap.turnNumber() + ", " + snap.quantumMs() + " ms quantum";
   g2.drawString(tt, cx - g2.getFontMetrics().stringWidth(tt) / 2, cy + 16);
  }

  private void drawTower(Graphics2D g2, int x, int y, int w, int h, RaceSnapshot snap, List<CarView> cars) {
   g2.setColor(CREAM); g2.setFont(fnt(1, 14)); g2.drawString("Timing tower", x, y + 14);
   List<CarView> ord = sortCars(cars, safe(snap.finishOrder()));
   double lead = ord.isEmpty() ? 0 : ord.get(0).position(); int base = y + 24;
   Shape oc = g2.getClip(); g2.setClip(x, base, w, max(1, h - 24));
   for (int s = 0; s < ord.size(); s++) {
    CarView v = ord.get(s); int ry = base + (int) rowY[v.id()];
    boolean run = v.id() == snap.currentTurnId() && !snap.raceOver();
    g2.setColor(run ? c(48, 52, 60) : c(38, 41, 47)); g2.fillRoundRect(x, ry, w, 24, 6, 6);
    g2.setColor(run ? AMBER : liv(v.id())); g2.fillRect(x, ry + 2, 4, 20);
    g2.setColor(CREAM); g2.setFont(fnt(run ? 1 : 0, 12)); g2.drawString(v.name(), x + 12, ry + 16);
    g2.setColor(STEEL); g2.setFont(nfnt(0, 12));
    String gap = v.status() == CarStatus.FINISHED ? "Fin " + (safe(snap.finishOrder()).indexOf(v.name()) + 1)
        : (s == 0 ? "Lead" : String.format("-%.1f", max(0.0, lead - v.position())));
    String rt = gap + "   " + v.turnsTaken() + "t";
    g2.drawString(rt, x + w - 8 - g2.getFontMetrics().stringWidth(rt), ry + 16);
   }
   g2.setClip(oc);
  }

  private void drawTicker(Graphics2D g2, int x, int y, int w, RaceSnapshot snap) {
   g2.setColor(CREAM); g2.setFont(fnt(1, 14)); g2.drawString("Event ticker", x, y + 14);
   List<String> logs = safe(snap.recentLog()); int[] al = {240, 175, 115, 70};
   for (int k = 0; k < 4 && logs.size() - 1 - k >= 0; k++) {
    String ln = logs.get(logs.size() - 1 - k).replaceFirst("^\\[[^]]*\\]\\s*", "");   // drop "[cycle | turn]" prefix
    g2.setColor(ca(CREAM, al[k])); g2.setFont(fnt(0, 12)); FontMetrics fm = g2.getFontMetrics();
    while (ln.length() > 8 && fm.stringWidth(ln) > w - 4) ln = ln.substring(0, ln.length() - 4) + "...";
    g2.drawString(ln, x, y + 34 + k * 17);
   }
  }

  private void drawPodium(Graphics2D g2, int tw, int h, RaceSnapshot snap, List<CarView> cars) {
   g2.setColor(ca(ASPHALT, 185)); g2.fillRect(0, 0, tw, h);
   int cw = min(460, tw - 40), ch = min(340, h - 60), cx = (tw - cw) / 2, cy = (h - ch) / 2;
   g2.setColor(c(32, 35, 41)); g2.fillRoundRect(cx, cy, cw, ch, 16, 16);
   g2.setColor(AMBER); g2.setStroke(new BasicStroke(2f)); g2.drawRoundRect(cx, cy, cw, ch, 16, 16);
   g2.setColor(CREAM); g2.setFont(fnt(1, 24));
   String hdr = snap.winner() != null ? "Race complete" : "Race stopped";
   g2.drawString(hdr, cx + (cw - g2.getFontMetrics().stringWidth(hdr)) / 2, cy + 36);

   List<String> fin = safe(snap.finishOrder());
   if (snap.winner() != null && !fin.isEmpty()) {
    int[][] sl = {{cw / 2 - 45, 70}, {cw / 2 - 145, 92}, {cw / 2 + 55, 104}};
    for (int s = 0; s < min(3, fin.size()); s++) {
     int sx = cx + sl[s][0], sy = cy + sl[s][1], bh = 152 - sl[s][1];
     g2.setColor(s == 0 ? AMBER : c(58, 64, 74)); g2.fillRoundRect(sx, sy + 20, 90, bh, 8, 8);
     g2.setColor(CREAM); g2.setFont(fnt(1, 12)); String lb = (s + 1) + ". " + fin.get(s);
     g2.drawString(lb, sx + (90 - g2.getFontMetrics().stringWidth(lb)) / 2, sy + 14);
    }
   }
   List<CarView> ord = sortCars(cars, fin);
   int y = cy + (snap.winner() != null ? 196 : 74);
   for (int i = snap.winner() != null ? min(3, fin.size()) : 0; i < ord.size() && y < cy + ch - 14; i++, y += 24) {
    CarView v = ord.get(i);
    g2.setColor(STEEL); g2.setFont(nfnt(1, 12)); g2.drawString(fin.contains(v.name()) ? (i + 1) + "." : "DNF", cx + 28, y);
    g2.setColor(liv(v.id())); g2.fillOval(cx + 66, y - 9, 9, 9);
    g2.setColor(CREAM); g2.drawString(v.name(), cx + 84, y);
    g2.setColor(STEEL); g2.setFont(nfnt(0, 12)); String st = String.format("%.1f units, %d turns", v.position(), v.turnsTaken());
    g2.drawString(st, cx + cw - 24 - g2.getFontMetrics().stringWidth(st), y);
   }
  }
 }
}
