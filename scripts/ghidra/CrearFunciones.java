// Ghidra (headless): crea una función en cada dirección de un archivo de texto (una por
// línea, hexadecimal). Se usa con la lista de funciones que descubrió psprecomp, para que
// el análisis automático tenga los límites correctos y haya referencias cruzadas.
//
//   analyzeHeadless build\ghidra DivaExtend -process eboot_08804000.bin \
//       -scriptPath scripts\ghidra -preScript CrearFunciones.java build\ghidra\funciones.txt
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;

import java.nio.file.Files;
import java.nio.file.Paths;
import java.util.List;

public class CrearFunciones extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        List<String> lines = Files.readAllLines(Paths.get(args[0]));
        int made = 0, had = 0, failed = 0;
        for (String line : lines) {
            line = line.trim();
            if (line.isEmpty()) continue;
            Address a = toAddr(Long.parseLong(line, 16));
            if (getFunctionAt(a) != null) { had++; continue; }
            disassemble(a);
            Function f = createFunction(a, null);
            if (f != null) made++; else failed++;
            if ((made + failed) % 2000 == 0) println("funciones: " + made + " creadas, " + failed + " fallidas");
        }
        println("listo: " + made + " creadas, " + had + " ya existían, " + failed + " fallidas");
    }
}
