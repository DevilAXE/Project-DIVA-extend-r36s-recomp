// Ghidra (headless): quita la marca «no retorna» a todas las funciones.
//
// El análisis «Non-Returning Functions - Discovered» de Ghidra marcó como que no
// retornan funciones normales del juego (p. ej. 0x0880ED9C, reproducir un efecto de
// sonido), y el decompilador cortaba todo lo que venía después de cada llamada. Los
// límites de las funciones ya los da psprecomp, así que aquí ninguna es «no retorna».
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;

public class QuitarNoReturn extends GhidraScript {
    @Override
    public void run() throws Exception {
        int n = 0;
        for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
            if (f.hasNoReturn()) {
                f.setNoReturn(false);
                n++;
            }
        }
        println("funciones corregidas: " + n);
    }
}
