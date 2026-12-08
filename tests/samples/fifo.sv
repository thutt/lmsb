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

// A small FIFO and its test.
`timescale 1ns / 1ps
`define MAX(a, b) \
  ((a) > (b) ? \
   (a) : (b))

package fifo_pkg;
  typedef enum logic [1:0] {
    IDLE,
    BUSY,
    DONE
  } state_t;

  typedef struct packed {
    logic [7:0] data;
    logic       last;
  } word_t;

  typedef class scoreboard;
  typedef interface class printable;
endpackage : fifo_pkg

interface bus_if (input logic clk);
  logic [7:0] data;
  logic       valid;

  clocking cb @(posedge clk);
    output data;
    output valid;
  endclocking

  default clocking cb;

  modport master (
    output data,
    output valid
  );
  modport slave (input data, input valid),
    monitor (input data);
endinterface

module fifo #(
  parameter int WIDTH = 8,
  parameter int DEPTH = 16
) (
  input  logic             clk,
  input  logic             rst_n,
  input  logic [WIDTH-1:0] din,
  output logic [WIDTH-1:0] dout,
  output logic             full
);
  localparam int AW = $clog2(DEPTH);

  logic [WIDTH-1:0] mem [DEPTH];
  logic [AW:0]      wptr,
    rptr;
  logic [7:0]       mask = 'hFF;

  assign full = (wptr[AW] != rptr[AW]) &&
    (wptr[AW-1:0] == rptr[AW-1:0]);
  assign dout = rst_n ? mem[rptr[AW-1:0]] :
    '0;

  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      wptr <= '0;
    end else if (!full) begin
      mem[wptr[AW-1:0]] <= din;
      wptr <= wptr + 1'b1;
    end else begin
      wptr <= wptr;
    end
  end

  always_comb begin
    unique case (wptr[1:0])
      2'b00: rptr = 'd0;
      2'b01: begin
        rptr = 'd1;
      end
      default:
        rptr = 'd2;
    endcase
  end

  always @*
    if (full)
      mask = 8'h0F;
    else
      mask = 8'hF0;

  `ifdef FORMAL
  property p_no_overflow;
    @(posedge clk) disable iff (!rst_n)
      full |-> ##1 $stable(wptr);
  endproperty

  sequence s_push;
    !full ##1 full;
  endsequence

  a_no_overflow: assert property (p_no_overflow)
  else $error("overflow");
  assume property (@(posedge clk) rst_n);
  cover property (@(posedge clk) s_push);
  `else
  initial $display("no formal");
  `endif

  generate
    for (genvar i = 0; i < DEPTH; i++) begin : g_init
      initial mem[i] = '0;
    end
  endgenerate

  function automatic int count(input int a,
                               input int b);
    return a + b;
  endfunction

  task automatic drive(
    input logic [7:0] value,
    output logic      ok
  );
    @(posedge clk);
    fork
      begin
        ok = 1'b1;
      end
      #10 ok = 1'b0;
    join_any
    disable fork;
    wait fork;
  endtask : drive
endmodule : fifo

module tb
  import fifo_pkg::*;
  (input logic clk);
  virtual interface bus_if vif;
  virtual bus_if vif2;
  extern module other (input a);
  import "DPI-C" context function void c_init(input int n);
  export "DPI-C" task sv_task;

  initial begin
    forever begin
      @(posedge clk)
        $display("tick");
    end
  end
endmodule

virtual class driver extends uvm_driver #(item);
  `uvm_component_utils(driver)

  extern function new(string name);
  extern virtual task run_phase(uvm_phase phase);
  pure virtual function void report();
  extern static protected task wait_done();

  rand bit [7:0] addr;
  rand bit [7:0] len;

  constraint c_addr {
    addr inside {[0:127]};
    if (addr > 64) {
      len < 4;
    } else {
      len < 8 &&
        len > 0;
    }
  }

  covergroup cg_addr @(posedge clk);
    coverpoint addr {
      bins low = {[0:63]};
      bins high = default;
    }
  endgroup

  virtual function void build_phase(
    uvm_phase phase
  );
    super.build_phase(phase);
    if (!uvm_config_db#(virtual bus_if)::get(this, "",
                                             "vif", vif))
      `uvm_fatal("NOVIF", "no interface")
    assert (randomize() with {
      addr < 10;
    })
    else `uvm_error("RAND", "failed")
  endfunction
endclass

interface class printable;
  pure virtual function string show();
endclass

program test;
  initial begin
    randcase
      1: $display("a");
      2: $display("b");
    endcase
  end
endprogram
