// Ghidra (headless): para cada dirección pedida, quién la referencia (llamadas, saltos,
// lecturas y escrituras de datos) y desde qué función. Necesita el proyecto analizado
// (CrearFunciones.java + análisis automático).
//
//   analyzeHeadless build\ghidra DivaExtend -process eboot_08804000.bin -noanalysis \
//       -scriptPath scripts\ghidra -postScript Referencias.java salida.txt 0897BED0 08D22D30
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.Reference;

import java.io.PrintWriter;

public class Referencias extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        try (PrintWriter out = new PrintWriter(args[0], "UTF-8")) {
            for (int i = 1; i < args.length; i++) {
                String s = args[i].startsWith("0x") ? args[i].substring(2) : args[i];
                Address a = toAddr(Long.parseLong(s, 16));
                Function target = getFunctionContaining(a);
                out.printf("== %s%s%n", a, target != null ? " (en " + target.getName() + ")" : "");
                int n = 0;
                for (Reference r : getReferencesTo(a)) {
                    Function from = getFunctionContaining(r.getFromAddress());
                    out.printf("   %s %-16s desde %s%n", r.getFromAddress(), r.getReferenceType(),
                               from != null ? from.getName() + " @" + from.getEntryPoint() : "?");
                    if (++n >= 200) { out.println("   ..."); break; }
                }
                if (n == 0) out.println("   (sin referencias)");
            }
        }
    }
}
