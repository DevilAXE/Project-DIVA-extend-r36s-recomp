// Ghidra (modo headless): decompila las funciones pedidas y las escribe en un archivo.
//
//   analyzeHeadless <proyecto> <nombre> -process <programa> -noanalysis \
//       -scriptPath scripts/ghidra -postScript Decompilar.java <salida.c> <dir1> <dir2> ...
//
// Las direcciones son hexadecimales (0x08981F40 o 08981F40). Si no hay función en esa
// dirección, se crea. La salida es código derivado del juego: va en build/, nunca a git.
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;

import java.io.PrintWriter;

public class Decompilar extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 2) {
            printerr("uso: Decompilar.java <salida.c> <dirección> ...");
            return;
        }
        DecompInterface dec = new DecompInterface();
        dec.openProgram(currentProgram);
        try (PrintWriter out = new PrintWriter(args[0], "UTF-8")) {
            for (int i = 1; i < args.length; i++) {
                String a = args[i].startsWith("0x") ? args[i].substring(2) : args[i];
                Address addr = toAddr(Long.parseLong(a, 16));
                Function f = getFunctionAt(addr);
                if (f == null) f = createFunction(addr, null);
                if (f == null) {
                    out.printf("/* %s: no hay función */%n%n", args[i]);
                    continue;
                }
                DecompileResults r = dec.decompileFunction(f, 120, monitor);
                out.printf("/* ==== %s (%s) ==== */%n", f.getEntryPoint(), f.getName());
                out.println(r.decompileCompleted() ? r.getDecompiledFunction().getC() : "/* falló: " + r.getErrorMessage() + " */");
                out.println();
            }
        }
        dec.dispose();
    }
}
