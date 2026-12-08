// Copyright (c) 2026 Logic Magicians Software
//
// lmsb is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free
// Software Foundation, either version 3 of the License, or (at your option)
// any later version.
//
// lmsb is distributed in the hope that it will be useful, but WITHOUT ANY
// WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
// FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
// details.
//
// You should have received a copy of the GNU General Public License along
// with lmsb.  If not, see <https://www.gnu.org/licenses/>.

// A small SystemC model: a clocked adder with a test bench.
#include <systemc>
#include <iostream>

using namespace sc_core;
using namespace sc_dt;

/* The adder adds two inputs on each rising edge of the clock. */
SC_MODULE(Adder)
{
    sc_in<bool> clk;
    sc_in<sc_uint<8> > a;
    sc_in<sc_uint<8> > b;
    sc_out<sc_uint<9> > sum;
    sc_signal<sc_logic> valid;
    sc_fifo<int> queue;

    void add()
    {
        sum.write(a.read() + b.read());
        valid = SC_LOGIC_1;
    }

    void watch()
    {
        while (true) {
            wait(clk.posedge_event());
            if (sum.read() == 0) {
                next_trigger(10, SC_NS);
            }
        }
    }

    SC_CTOR(Adder) : queue(4)
    {
        SC_METHOD(add);
        sensitive << clk.pos();
        dont_initialize();
        SC_THREAD(watch);
    }
};

const char *banner = R"(adder "v1"
second line)";

int
sc_main(int argc, char **argv)
{
    sc_clock clock("clock", 10, SC_NS, 0.5);
    sc_signal<sc_uint<8> > x;
    sc_signal<sc_uint<8> > y;
    sc_signal<sc_uint<9> > z;
    sc_time period(1.5e-3, SC_US);
    Adder adder("adder");
    sc_trace_file *trace = sc_close_vcd_trace_file("wave");

    adder.clk(clock);
    adder.a(x);
    adder.b(y);
    adder.sum(z);
    sc_trace(trace, z, "z");
    x = 0x1F;
    y = 'a';
    switch (argc) {
        case 1:
            sc_start(100, SC_NS);
            break;
        default:
            sc_start();
    }
    sc_close_vcd_trace_file(trace);
    sc_stop();

    return 0;
}
