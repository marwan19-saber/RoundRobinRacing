package racing;

/** Life-cycle states of a car thread. */
public enum CarStatus {
    WAITING,   // ready, blocked on the turnGranted condition until the scheduler picks it
    RUNNING,   // currently holds the CPU turn (its quantum)
    BLOCKED,   // temporarily blocked: hit an obstacle and loses its next turn
    FINISHED   // crossed the finish line; never scheduled again
}
