// Export Ghidra's C-like reconstruction with an address index and explicit failures.
// @category ReShade
import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.program.model.listing.Function;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.io.PrintWriter;

public class ExportSource extends GhidraScript {
    @Override public void run() throws Exception {
        Path folder = Path.of(getScriptArgs()[0]);
        DecompInterface decompiler = new DecompInterface();
        try (PrintWriter code = new PrintWriter(Files.newBufferedWriter(folder.resolve("reconstructed.c"), StandardCharsets.UTF_8));
             PrintWriter index = new PrintWriter(Files.newBufferedWriter(folder.resolve("functions.partial.tsv"), StandardCharsets.UTF_8))) {
            if (!decompiler.openProgram(currentProgram)) throw new IllegalStateException("Cannot open program");
            index.println("address\tname\tstatus");
            for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
                monitor.checkCancelled();
                if (f.isExternal()) continue;
                DecompileResults result = decompiler.decompileFunction(f, 25, monitor);
                boolean ok = result.decompileCompleted() && result.getDecompiledFunction() != null;
                index.printf("%s\t%s\t%s%n", f.getEntryPoint(), f.getName(), ok ? "recovered" : "unavailable");
                if (ok) {
                    code.printf("\n/* %s */\n", f.getEntryPoint());
                    code.println(result.getDecompiledFunction().getC());
                }
            }
            if (code.checkError() || index.checkError()) throw new java.io.IOException("Output write failed");
        } finally {
            decompiler.dispose();
        }
        Files.move(folder.resolve("functions.partial.tsv"), folder.resolve("functions.tsv"));
    }
}
