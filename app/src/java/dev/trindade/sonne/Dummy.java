package dev.trindade.sonne;

/**
 * Nothing uses it: the app is native. But KernelSU does not accept an app with hasCode=false, and
 * with hasCode=true Android needs a classes.dex.
 */
final class Dummy {
    private Dummy() {
    }
}
