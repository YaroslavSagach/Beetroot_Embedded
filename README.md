
<h3><b>Mini Project 1.</b> Photoresistor + Relay module. </h3>

[[view source](MiniProject_1/src/main.cpp)]

<p>
A simple ESP32 project using a photoresistor to detect light. When it gets dark, the relay is activated and an LED turns on automatically.
</p>

<p>
  <img src="images/project1_1.jpeg" width="20%">
</p>

<p>
EMA filtration with alpha = 0.2 :
</p>

<p>
  <img src="images/project1_1_filter.png" width="700">
</p>


<h3><b>Mini Project 2.</b> Traffic light. </h3>

[[view source](MiniProject_2/src/main.cpp)]

<p>
A simple ESP32 project simulating traffic lights, with user of timers, interrupts and debounce for button.
</p>

<p align="left">
  <img src="images/project2_1.jpg" width="20%">
  <img src="images/project2_2.jpg" width="20%">
</p>


<h3><b>Mini Project 3.</b> Safe. </h3>

[[view source](MiniProject_3/main/main.c)]

<p>
An ESP32 project, using encoder, buzzer and servo. Simulating the work of safe. 
</p>

<h3><b>Mini Project 4.</b> Weather station + logger. </h3>

[[view source](MiniProject_4/main/main.c)]

<p>
A small data logger built on ESP-IDF. It measures temperature, humidity and pressure, shows them on an OLED display together with the current time, and keeps a timestamped history in RAM. The whole device is controlled with a single rotary encoder, and a UART console lets you read data and configure the clock from a PC.
</p>

<p align="left">
  <img src="images/project4_1.jpg" width="20%">
  <img src="images/project4_2.jpg" width="20%">
</p>

<h3><b>Mini Project 5.</b> Regulative heater using PID controller </h3>

[[view source](MiniProject_5/main/main.c)]

<p>
The idea of the project is to keep a resistive heater about 10 °C above room temperature, using an NTC thermistor for feedback and a PID controller that drives the heater's separately powered circuit through a transistor with PWM. The BOOT button switches between preset Kp values to help with tuning, and an LED lights up when the temperature is within 0.5 °C of the target.
</p>

<p align="left">
  <img src="images/project5_1.jpg" width="20%">
</p>