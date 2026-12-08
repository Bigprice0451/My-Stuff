"""An isolated input target for the game's focus-away/return manual test.

Launch this during an idle game test. It accepts harmless keyboard/mouse input
so testing never types into a user's document or another application. Close it
afterward; a five-minute timeout also prevents an abandoned test window.
"""
import tkinter as tk

window = tk.Tk()
window.title('Lost Legacy focus test - disposable input target')
window.geometry('640x240+600+300')
label = tk.Label(window, text='Focus test target\nKeyboard and mouse input here are harmless.',
                 font=('Segoe UI', 14), padx=20, pady=30)
label.pack(fill='both', expand=True)
status = tk.Label(window, text='Waiting for input', font=('Segoe UI', 11))
status.pack(pady=12)
window.bind('<KeyPress>', lambda event: status.config(text='Received key: ' + event.keysym))
window.bind('<Button>', lambda event: status.config(text=f'Received mouse button: {event.num}'))
window.after(300000, window.destroy)
window.mainloop()
