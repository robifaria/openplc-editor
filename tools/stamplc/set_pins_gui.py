#!/usr/bin/env python3
"""Ventana para escribir el pin mapping completo del StamPLC en un proyecto OpenPLC.
A window to write the full StamPLC pin mapping into an OpenPLC project.

Es set_pins.py con botones, en espanol o en ingles (se elige arriba a la derecha y se
recuerda). It is set_pins.py with buttons, in Spanish or English (chosen top right and
remembered).

Cierra el proyecto en el editor antes de escribir y abrelo despues.
Close the project in the editor before writing and open it again afterwards.

Uso / Usage:
    python3 tools/stamplc/set_pins_gui.py [carpeta del proyecto / project folder]
"""
import json
import sys
from pathlib import Path

try:
    import tkinter as tk
    from tkinter import filedialog, messagebox, ttk
except ImportError:
    sys.exit('Este Python no tiene tkinter / This Python has no tkinter.\n'
             'Fedora: sudo dnf install python3-tkinter   Debian/Ubuntu: sudo apt install python3-tk\n'
             '(o / or: tools/stamplc/set_pins.py)')

sys.path.insert(0, str(Path(__file__).resolve().parent))
import set_pins  # noqa: E402

AJUSTES = Path.home() / '.config' / 'stamplc-tools.json'
IDIOMAS = {'Español': 'es', 'English': 'en'}

T = {
    'es': {
        'title': 'StamPLC: pin mapping', 'project': 'Proyecto:', 'choose': 'Elegir carpeta…',
        'write': 'Escribir pin mapping', 'check': 'Comprobar (list_io)', 'close': 'Cerrar',
        'lang': 'Idioma:',
        'intro': ('Elige la carpeta del proyecto (la que contiene devices/ y project.json).\n\n'
                  'Antes de escribir, cierra el proyecto en el editor; ábrelo después.'),
        'dialog': 'Carpeta del proyecto OpenPLC',
        'press': 'Pulsa "Escribir pin mapping" para aplicarlo.',
        'confirm_t': 'Escribir pin mapping',
        'confirm': '¿Escribir las {n} filas del {p} en\n{r}?\n\nEl proyecto debe estar cerrado en el editor.',
        'error_t': 'No se pudo escribir', 'written': 'Escrito {}',
    },
    'en': {
        'title': 'StamPLC: pin mapping', 'project': 'Project:', 'choose': 'Choose folder…',
        'write': 'Write pin mapping', 'check': 'Check (list_io)', 'close': 'Close',
        'lang': 'Language:',
        'intro': ('Choose the project folder (the one with devices/ and project.json).\n\n'
                  'Close the project in the editor before writing; open it again afterwards.'),
        'dialog': 'OpenPLC project folder',
        'press': 'Press "Write pin mapping" to apply it.',
        'confirm_t': 'Write pin mapping',
        'confirm': 'Write the {n} {p} rows into\n{r}?\n\nThe project must be closed in the editor.',
        'error_t': 'Could not write', 'written': 'Written {}',
    },
}


def leer_ajustes():
    try:
        return json.loads(AJUSTES.read_text(encoding='utf-8'))
    except (OSError, ValueError):
        return {}


def guardar_ajustes(d):
    try:
        AJUSTES.parent.mkdir(parents=True, exist_ok=True)
        AJUSTES.write_text(json.dumps(d, indent=2), encoding='utf-8')
    except OSError:
        pass  # sin ajustes guardados, la proxima vez se usa el idioma del sistema


class Ventana:
    def __init__(self, raiz):
        self.raiz = raiz
        self.estado = None
        self.ultimo = None  # ('intro' | 'analisis' | 'texto', texto) para retraducir
        ajustes = leer_ajustes()
        self.lang = ajustes.get('lang') if ajustes.get('lang') in T else set_pins.idioma_por_defecto()
        raiz.geometry('980x640')
        raiz.minsize(640, 400)

        arriba = ttk.Frame(raiz, padding=10)
        arriba.pack(fill='x')
        self.l_project = ttk.Label(arriba)
        self.l_project.pack(side='left')
        self.carpeta = tk.StringVar(value=ajustes.get('last', ''))
        entrada = ttk.Entry(arriba, textvariable=self.carpeta)
        entrada.pack(side='left', fill='x', expand=True, padx=6)
        entrada.bind('<Return>', lambda _e: self.analizar())
        self.b_choose = ttk.Button(arriba, command=self.elegir)
        self.b_choose.pack(side='left')

        botones = ttk.Frame(raiz, padding=(10, 0, 10, 6))
        botones.pack(fill='x')
        self.b_escribir = ttk.Button(botones, command=self.escribir, state='disabled')
        self.b_escribir.pack(side='left')
        self.b_comprobar = ttk.Button(botones, command=self.comprobar, state='disabled')
        self.b_comprobar.pack(side='left', padx=6)
        self.b_close = ttk.Button(botones, command=raiz.destroy)
        self.b_close.pack(side='right')
        self.idioma = tk.StringVar(value=[k for k, v in IDIOMAS.items() if v == self.lang][0])
        combo = ttk.Combobox(botones, textvariable=self.idioma, values=list(IDIOMAS),
                             state='readonly', width=9)
        combo.pack(side='right', padx=(0, 12))
        combo.bind('<<ComboboxSelected>>', lambda _e: self.cambiar_idioma())
        self.l_lang = ttk.Label(botones)
        self.l_lang.pack(side='right', padx=(0, 4))

        marco = ttk.Frame(raiz, padding=(10, 0, 10, 10))
        marco.pack(fill='both', expand=True)
        self.texto = tk.Text(marco, wrap='none', font=('monospace', 10), state='disabled')
        barra_v = ttk.Scrollbar(marco, orient='vertical', command=self.texto.yview)
        barra_h = ttk.Scrollbar(marco, orient='horizontal', command=self.texto.xview)
        self.texto.configure(yscrollcommand=barra_v.set, xscrollcommand=barra_h.set)
        self.texto.grid(row=0, column=0, sticky='nsew')
        barra_v.grid(row=0, column=1, sticky='ns')
        barra_h.grid(row=1, column=0, sticky='ew')
        marco.rowconfigure(0, weight=1)
        marco.columnconfigure(0, weight=1)

        self.rotular()
        self.ultimo = ('intro', None)
        self.mostrar(self.t['intro'])

    @property
    def t(self):
        return T[self.lang]

    def rotular(self):
        t = self.t
        self.raiz.title(t['title'])
        self.l_project.configure(text=t['project'])
        self.b_choose.configure(text=t['choose'])
        self.b_escribir.configure(text=t['write'])
        self.b_comprobar.configure(text=t['check'])
        self.b_close.configure(text=t['close'])
        self.l_lang.configure(text=t['lang'])

    def cambiar_idioma(self):
        self.lang = IDIOMAS[self.idioma.get()]
        ajustes = leer_ajustes()
        ajustes['lang'] = self.lang
        guardar_ajustes(ajustes)
        self.rotular()
        tipo = self.ultimo[0] if self.ultimo else 'intro'
        if tipo == 'intro':
            self.mostrar(self.t['intro'])
        elif tipo == 'analisis':
            self.analizar()
        elif tipo == 'comprobar':
            self.comprobar()

    def mostrar(self, texto):
        self.texto.configure(state='normal')
        self.texto.delete('1.0', 'end')
        self.texto.insert('1.0', texto)
        self.texto.configure(state='disabled')

    def elegir(self):
        inicial = self.carpeta.get() or str(Path.home() / 'Proyectos')
        if not Path(inicial).is_dir():
            inicial = str(Path.home())
        elegida = filedialog.askdirectory(title=self.t['dialog'], initialdir=inicial, mustexist=True)
        if elegida:
            self.carpeta.set(elegida)
            self.analizar()

    def analizar(self):
        self.estado = None
        self.b_escribir.configure(state='disabled')
        self.b_comprobar.configure(state='disabled')
        carpeta = self.carpeta.get().strip()
        if not carpeta:
            return
        self.ultimo = ('analisis', None)
        try:
            self.estado = set_pins.cargar(carpeta, self.lang)
        except (ValueError, OSError) as err:
            self.mostrar(str(err))
            return
        ajustes = leer_ajustes()
        ajustes['last'] = carpeta
        guardar_ajustes(ajustes)
        self.b_comprobar.configure(state='normal')
        texto = '\n'.join(set_pins.resumen(self.estado, self.lang))
        if not self.estado['sin_cambios']:
            self.b_escribir.configure(state='normal')
            texto += '\n\n' + self.t['press']
        self.mostrar(texto)

    def escribir(self):
        if self.estado is None or self.estado['sin_cambios']:
            return
        t = self.t
        if not messagebox.askyesno(t['confirm_t'], t['confirm'].format(
                n=len(self.estado['nuevas']), p=set_pins.PLACA, r=self.estado['ruta'])):
            return
        try:
            set_pins.escribir(self.estado)
        except OSError as err:
            messagebox.showerror(t['error_t'], str(err))
            return
        ruta = self.estado['ruta']
        self.analizar()
        self.ultimo = ('comprobar', None)
        self.mostrar(t['written'].format(ruta) + '\n\n'
                     + set_pins.comprobar(self.carpeta.get().strip(), self.lang))

    def comprobar(self):
        self.ultimo = ('comprobar', None)
        self.mostrar(set_pins.comprobar(self.carpeta.get().strip(), self.lang))


def main():
    raiz = tk.Tk()
    v = Ventana(raiz)
    if len(sys.argv) > 1:  # carpeta opcional en la linea de ordenes
        v.carpeta.set(sys.argv[1])
        v.analizar()
    raiz.mainloop()


if __name__ == '__main__':
    main()
